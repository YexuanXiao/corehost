#pragma once

#include "libcoreio/condrv_io.hpp"
#include "libcorepty/console_session.hpp"
#include "console_control_transport.hpp"
#include "utility/numeric.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "libcoreio/process_registry.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/console_shared_state.hpp"
#include "libcoreio/input_payload.hpp"
#include "libcorepty/console_connect.hpp"
#include "window_initializer.hpp"
#include "real_window_source.hpp"
#include "libcoreui/renderer_view_worker.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "window_clipboard.hpp"
#include "uia_provider.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/wait.hpp"
#include "win32/com_apartment.hpp"

#include <Windows.h>
#include <atomic>
#include <cassert>
#include <cmath>
#include <optional>
#include <optional>
#include <dwmapi.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <shared_mutex>
#include <string>
#include <utility>

namespace corehost::window
{

// Real-window composition: real HWND input, ConDrv server, console kernel and
// renderer_view worker. Clipboard/UIA/TSF composition are separate modules.
template <typename Transport, typename Control = local_console_control, typename Initializer = no_connect_initializer>
class real_window_app
{
  public:
    real_window_app(Transport &transport, coreio::process_registry &processes, win32::handle_view server,
                    Initializer initializer, short width, short height, const config::corehost_config &config,
                    window_launch_options launch, win32::u16cstring_view initial_title, win32::handle_view input_event,
                    Control control)
        : transport_{transport}, processes_{processes}, payload_{server},
          context_{interop::cell_extent{interop::to_column_count(static_cast<std::size_t>(width)),
                                        interop::to_row_count(static_cast<std::size_t>(height))},
                   input_event, config.console.text_measurement, config.console.ambiguous_is_wide,
                   input_space_event_.view()},
          api_{context_.screen(), context_.state(), context_.input(), objects_, window_endpoint_, processes, payload_},
          session_{transport_, coreio::server_connection{server}, server, context_, api_, processes, objects_, *this},
          server_handle_{server}, control_{std::move(control)}, initializer_{std::move(initializer)}, config_{config},
          window_{config_, launch, *this}, title_{initial_title.data(), initial_title.size()}, clipboard_{config_},
          renderer_{config_, *this, shared_.damage_event()}
    {
        context_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        LOG2("app console config::text_measurement=%d ambiguous_is_wide=%d",
             static_cast<int>(config.console.text_measurement), config.console.ambiguous_is_wide ? 1 : 0);
        initializer_.apply(session_.connection(), context_, server_handle_);
    }

    real_window_app(const real_window_app &) = delete;
    real_window_app &operator=(const real_window_app &) = delete;

    class shutdown_guard
    {
      public:
        explicit shutdown_guard(real_window_app &app) noexcept : app_{app}
        {
        }

        shutdown_guard(const shutdown_guard &) = delete;
        shutdown_guard &operator=(const shutdown_guard &) = delete;

        ~shutdown_guard()
        {
            app_.shutdown();
        }

      private:
        real_window_app &app_;
    };

    // 剪贴板动作在锁内只做记录，真正的系统调用留到解锁后：OpenClipboard 会因
    // 其它进程占用而阻塞任意长，持锁等它会拖住所有需要控制台锁的线程。
    enum class clipboard_action
    {
        none,
        copy,
        paste,
    };

    bool on_window_input(const window_input_event &event)
    {
        bool closed = false;
        clipboard_action action = clipboard_action::none;

        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            closed = handle_input(event);
            action = pending_clipboard_;
            pending_clipboard_ = clipboard_action::none;
            session_.complete_pending();
            shared_.bump_damage();
            submit_view(event.type != window_input_event::kind::mouse);
        }

        // 锁已释放：这里才可以碰剪贴板。
        run_clipboard_action(action);
        return closed;
    }

    // 锁外调用：剪贴板 IO；需要写控制台状态的部分再单独拿锁。
    void run_clipboard_action(clipboard_action action)
    {
        switch (action)
        {
        case clipboard_action::none:
            pending_copy_text_.clear();
            return;
        case clipboard_action::copy: {
            if (pending_copy_text_.empty())
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                (void)selection_text_into(pending_copy_text_);
            }
            if (!pending_copy_text_.empty())
            {
                (void)commit_copy(pending_copy_text_);
            }
            pending_copy_text_.clear();
            return;
        }
        case clipboard_action::paste: {
            pending_copy_text_.clear();
            const auto text = read_clipboard();
            if (!text)
            {
                return;
            }
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            apply_clipboard_text(*text);
            session_.complete_pending();
            shared_.bump_damage();
            submit_view();
            return;
        }
        }
    }
    // 只有 UIA 的 select 回调会走到这里，而它在 UI 线程上执行；console_state 归控制台
    // 线程独占，因此必须持控制台锁写入，否则与 handle_input 的写入构成竞态。
    void select_cells(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        context_.state().set_selection(anchor_x, anchor_y, caret_x, caret_y, context_.screen().width(),
                                       context_.screen().height());
    }

    void request_stop() noexcept
    {
        quit_event_.set();
        transport_.request_stop();
    }

    // Outer window size for the requested client area. Cell metrics come from
    // the configured font at the requested DPI; the scrollbar width is part of
    // the client area but not of the console grid.
    [[nodiscard]] SIZE initial_window_size(short columns, short rows, UINT dpi) const noexcept
    {
        const auto metrics = renderer_.cell_metrics_for_dpi(dpi);
        const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi) / 96.0f;
        const auto client_width = static_cast<float>(columns) * metrics.advance + scrollbar_width;
        const auto client_height = static_cast<float>(rows) * (metrics.ascent + metrics.descent + metrics.line_gap);
        RECT frame{0, 0, static_cast<LONG>(std::ceil(client_width)), static_cast<LONG>(std::ceil(client_height))};
        (void)::AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_NOREDIRECTIONBITMAP, dpi);
        return SIZE{frame.right - frame.left, frame.bottom - frame.top};
    }

    void update_minimum_window_size()
    {
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto grid = renderer_.grid_size();
        const auto columns = grid.columns;
        const auto rows = grid.rows;
        const auto client_width = client.right - client.left;
        const auto client_height = client.bottom - client.top;
        if (columns < 2 || rows < 2 || client_width <= 0 || client_height <= 0)
        {
            return;
        }
        const auto cell_width = static_cast<double>(client_width) / static_cast<double>(columns);
        const auto cell_height = static_cast<double>(client_height) / static_cast<double>(rows);
        const auto minimum_client_width =
            static_cast<int>(std::ceil(static_cast<float>(config::default_min_columns) * cell_width));
        const auto minimum_client_height =
            static_cast<int>(std::ceil(static_cast<float>(config::default_min_rows) * cell_height));
        RECT frame{0, 0, minimum_client_width, minimum_client_height};
        const auto style = ::GetWindowLongPtrW(window_.handle(), GWL_STYLE);
        const auto ex_style = ::GetWindowLongPtrW(window_.handle(), GWL_EXSTYLE);
        (void)::AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(style), FALSE, static_cast<DWORD>(ex_style), dpi_);
        window_.set_minimum_track_size(frame.right - frame.left, frame.bottom - frame.top);
    }

    void start()
    {

        LOG2("app start window");
        // Create the hidden window at zero size. The real client area is set
        // only after the monitor DPI is known.
        window_.set_initial_size(SIZE{0, 0});
        window_.set_initial_title(std::u16string_view{context_.state().title.data(), context_.state().title.size()});
        window_.start();
        dpi_ = ::GetDpiForWindow(window_.handle());
        assert(dpi_ != 0);
        window_.set_size(initial_window_size(static_cast<short>(context_.screen().width()),
                                             static_cast<short>(context_.screen().height()), dpi_));
        LOG2("app window created dpi=%u", dpi_);
        if (config_.accessibility.uia_enable)
        {
            window_.set_uia_factory(*this);
        }

        renderer_.set_dark(resolved_dark());
        apply_window_appearance();
        window_endpoint_.hwnd = reinterpret_cast<std::uintptr_t>(window_.handle());
        // UI 线程持控制台锁把窗口输入直写进控制台，不再经过 mailbox。
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            submit_view();
        }
        // 渲染线程自己拉取状态：provider 在控制台锁内同步镜像，damage 事件
        // 是唯一的唤醒信号。
        {
            const auto client = window_.client_size();
            set_client_size(static_cast<std::uint32_t>(client.cx), static_cast<std::uint32_t>(client.cy));
        }
        renderer_.start(window_.handle());
        // 等渲染器报告首帧网格尺寸：无限等待，但同时监视 stop，避免渲染器
        // 初始化失败时永久挂起。
        if (!renderer_.wait_for_initial_grid())
        {
            LOG2("renderer never reported a grid; aborting startup");
            return;
        }
        const auto initial_grid = renderer_.grid_size();
        if (initial_grid.columns > 1 && initial_grid.rows > 1)
        {
            // 窗口模式不需要 ingress：尺寸与清屏属于 kernel 自身。
            context_.resize(static_cast<std::uint16_t>(initial_grid.columns),
                            static_cast<std::uint16_t>(initial_grid.rows));
            update_minimum_window_size();
            grid_ready_ = true;
        }
        LOG2("app window first grid ready, showing");
        window_.show();
        LOG2("app server start");
        session_.start();
    }

    // 输入队列的容量判断也在中断通道内，与写入方保持同一把锁。
    [[nodiscard]] bool input_full() noexcept
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        return context_.input().full();
    }

    static constexpr DWORD unavailable_exit_code = 0xFFFFFFFFu;

    [[nodiscard]] bool keep_client_window(DWORD exit_code, bool has_read_input) const noexcept
    {
        return config::keeps_window_on_client_exit(config_.window_behavior.exit_policy,
                                                   config::is_abnormal_client_exit(exit_code), has_read_input);
    }

    [[nodiscard]] bool policy_may_keep_window() const noexcept
    {
        const auto policy = config_.window_behavior.exit_policy;
        return config::has_flag(policy, config::client_exit_policy::open_always) ||
               config::has_flag(policy, config::client_exit_policy::open_on_error) ||
               config::has_flag(policy, config::client_exit_policy::open_on_readed_input);
    }

    static void append_exit_code_hex(std::u16string &out, DWORD exit_code)
    {
        out.append(u"0x");
        const auto digits_begin = out.size();
        utility::append_integer(out, exit_code, 16);
        const auto digits = out.size() - digits_begin;
        assert(digits <= 8);
        out.insert(digits_begin, 8 - digits, u'0');
        for (auto index = digits_begin; index < out.size(); ++index)
        {
            auto &ch = out[index];
            if (ch >= u'a' && ch <= u'f')
            {
                ch = static_cast<char16_t>(ch - u'a' + u'A');
            }
        }
    }

    static void append_command_line(std::u16string &out, std::u16string_view command_line)
    {
        if (command_line.empty())
        {
            out.append(u"<unknown>");
            return;
        }
        for (const auto ch : command_line)
        {
            out.push_back(ch == u'\r' || ch == u'\n' ? u' ' : ch);
        }
    }

    void append_client_exit_notice(DWORD exit_code, std::u16string_view command_line)
    {
        std::u16string line;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            auto &screen = context_.screen();
            const auto &state = context_.state();

            line.append(u"[corehost] client exited: ");
            if (exit_code != unavailable_exit_code)
            {
                append_exit_code_hex(line, exit_code);
                line.append(u" (");
                utility::append_integer(line, exit_code);
                line.push_back(u')');
            }
            else
            {
                line.append(u"unavailable");
            }
            screen.append_line(line, state.default_style, state.measurement, state.ambiguous_is_wide);

            line.clear();
            line.append(u"[corehost] command: ");
            append_command_line(line, command_line);
            screen.append_line(line, state.default_style, state.measurement, state.ambiguous_is_wide);

            shared_.bump_damage();
        }

        renderer_.set_scroll_row(0);

        line.clear();
        line.append(title_);
        line.append(u" (client exited: ");
        if (exit_code != unavailable_exit_code)
        {
            append_exit_code_hex(line, exit_code);
        }
        else
        {
            line.append(u"unavailable");
        }
        line.push_back(u')');
        LOG2("client exit notice title length=%zu", line.size());
        window_.set_title(line);
    }

    enum class wait_kind : std::uint8_t
    {
        quit,
        server,
        client,
        input_space,
    };

    [[nodiscard]] wait_kind wait_quit()
    {
        const auto result = win32::wait_any(quit_event_, INFINITE);
        assert(result.signaled());
        return wait_kind::quit;
    }

    [[nodiscard]] wait_kind wait_quit_server()
    {
        const auto result = win32::wait_any(quit_event_, session_.stopped_event(), INFINITE);
        assert(result.signaled());
        return result.index == 0 ? wait_kind::quit : wait_kind::server;
    }

    [[nodiscard]] wait_kind wait_quit_client(win32::handle_view client_process)
    {
        const auto result = win32::wait_any(quit_event_, client_process, INFINITE);
        assert(result.signaled());
        return result.index == 0 ? wait_kind::quit : wait_kind::client;
    }

    [[nodiscard]] wait_kind wait_quit_server_client(win32::handle_view client_process)
    {
        const auto result = win32::wait_any(quit_event_, session_.stopped_event(), client_process, INFINITE);
        assert(result.signaled());
        switch (result.index)
        {
        case 0:
            return wait_kind::quit;
        case 1:
            return wait_kind::server;
        case 2:
            return wait_kind::client;
        default:
            std::unreachable();
        }
    }

    [[nodiscard]] wait_kind wait_quit_server_client_input(win32::handle_view client_process)
    {
        const auto result =
            win32::wait_any(quit_event_, session_.stopped_event(), client_process, input_space_event_, INFINITE);
        assert(result.signaled());
        switch (result.index)
        {
        case 0:
            return wait_kind::quit;
        case 1:
            return wait_kind::server;
        case 2:
            return wait_kind::client;
        case 3:
            return wait_kind::input_space;
        default:
            std::unreachable();
        }
    }

    [[nodiscard]] wait_kind next_wait_event(bool watch_server, bool watch_client, bool watch_for_input,
                                            win32::handle_view client_process)
    {
        if (watch_server)
        {
            if (!watch_client)
            {
                return wait_quit_server();
            }
            return watch_for_input ? wait_quit_server_client_input(client_process)
                                   : wait_quit_server_client(client_process);
        }
        return watch_client ? wait_quit_client(client_process) : wait_quit();
    }

    void wait(win32::handle_view client_process = {}, std::u16string_view client_command_line_view = {})
    {
        bool watch_server = true;
        bool watch_client = client_process.valid();
        const std::u16string_view client_command_line = client_command_line_view;
        DWORD client_exit_code = unavailable_exit_code;

        for (;;)
        {
            const bool wait_for_input =
                !client_exited_.load(std::memory_order_relaxed) && !server_stopped_ && input_full();
            if (wait_for_input)
            {
                input_space_event_.reset();
            }

            const auto kind = next_wait_event(watch_server, watch_client, wait_for_input, client_process);
            if (kind == wait_kind::quit)
            {
                break;
            }
            if (kind == wait_kind::input_space)
            {
                continue;
            }
            if (kind == wait_kind::server)
            {
                watch_server = false;
                server_stopped_ = true;
                if (!client_process.valid() || !policy_may_keep_window())
                {
                    break;
                }
                if (client_exited_.load(std::memory_order_relaxed) && !exit_notice_printed_)
                {
                    append_client_exit_notice(client_exit_code, client_command_line);
                    exit_notice_printed_ = true;
                }
                continue;
            }

            assert(kind == wait_kind::client);
            watch_client = false;
            client_exited_.store(true, std::memory_order_release);
            DWORD code = unavailable_exit_code;
            (void)::GetExitCodeProcess(client_process.get(), &code);
            client_exit_code = code;

            bool has_read_input = false;
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                has_read_input = context_.state().has_read_input;
            }
            if (!keep_client_window(code, has_read_input))
            {
                break;
            }
            if (server_stopped_ && !exit_notice_printed_)
            {
                append_client_exit_notice(code, client_command_line);
                exit_notice_printed_ = true;
            }
        }

        // 窗口关闭时先通知客户端。client 已经退出时不可以再向它投递。
        if (!client_exited_.load(std::memory_order_relaxed))
        {
            LOG2("app delivering CTRL_CLOSE before stop");
            deliver_ctrl_event(CTRL_CLOSE_EVENT);
        }
    }

    void run()
    {
        win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
        shutdown_guard guard{*this};
        start();
        wait();
    }

    // 由 ConDrv 读线程直接调用：只持锁处理这一帧并置 damage。
    //
    // 不能在这里调用 submit_view()：它内部的 KillTimer 要求窗口线程，
    // NotifyTextChanged 要求已初始化的 COM，读线程两样都没有。渲染线程等的是
    // damage_event，bump_damage 已经置位了它，重绘不需要额外动作。
    [[nodiscard]] bool handle(coreio::io_msg &message, win32::handle_view completion)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        session_.handle_frame(message, completion);
        if (!context_.input().empty())
        {
            session_.complete_pending();
        }
        shared_.bump_damage();
        return true;
    }

  private:
    template <typename>
    friend class real_window_source;

    IRawElementProviderSimple *create()
    {
        return install_uia_provider();
    }

    IRawElementProviderSimple *install_uia_provider()
    {
        auto provider = winrt::make<uia_provider>(
            window_.handle(), renderer_.mirror(), renderer_.mirror_lock(),
            uia_scroll_target{this, &real_window_app::uia_scroll_rows, &real_window_app::uia_select});
        uia_provider_ = provider.as<IRawElementProviderSimple>();
        uia_events_ = provider.as<IUiaEvents>();
        return uia_provider_.get();
    }

    // auto 模式跟随系统/应用生效主题，其余模式由配置决定。
    [[nodiscard]] bool resolved_dark() const noexcept
    {
        return config_.color.mode == config::theme_mode::auto_mode
                   ? window_.app_theme() == winrt::WindowsUdk::UI::Themes::VisualTheme::Dark
                   : config_.color.mode == config::theme_mode::dark;
    }
    void apply_app_theme(winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        const bool dark = theme == winrt::WindowsUdk::UI::Themes::VisualTheme::Dark;
        LOG2("app theme changed dark=%d", dark ? 1 : 0);
        renderer_.set_dark(dark);
        apply_window_appearance();
    }

    // 窗口范围取两者中更受限的一个：范围越小越可见。
    [[nodiscard]] static config::surface_scope narrower_scope(config::surface_scope a, config::surface_scope b) noexcept
    {
        const auto rank = [](config::surface_scope value) {
            switch (value)
            {
            case config::surface_scope::content:
                return 0;
            case config::surface_scope::title:
                return 1;
            case config::surface_scope::all:
                return 2;
            }
            return 2;
        };
        return rank(a) <= rank(b) ? a : b;
    }

    // DWMWA_SYSTEMBACKDROP_TYPE 的取值；none 返回 0 表示不设置。
    [[nodiscard]] static int backdrop_type(config::backdrop_mode mode) noexcept
    {
        switch (mode)
        {
        case config::backdrop_mode::none:
            return 0;
        case config::backdrop_mode::mica:
            return 2; // DWMSBT_MAINWINDOW
        case config::backdrop_mode::mica_alt:
            return 4; // DWMSBT_TABBEDWINDOW
        case config::backdrop_mode::acrylic:
            return 3; // DWMSBT_TRANSIENTWINDOW
        }
        return 0;
    }

    [[nodiscard]] bool apply_backdrop(HWND hwnd) noexcept
    {
        const int type = backdrop_type(config_.window_behavior.backdrop);
        if (type == 0)
        {
            return false;
        }
        const auto result = ::DwmSetWindowAttribute(hwnd, 38, &type, sizeof(type));
        LOG2("window backdrop mode=%d hr=%08x", type, static_cast<unsigned>(result));
        return SUCCEEDED(result);
    }

    // DWM 没有“只对标题栏/只对内容区”应用 backdrop 的窗口属性，范围只能通过
    // 清屏色 alpha 表达：content 让内容区透明，all 让整个客户区透明；
    // title 保持不透明，只让系统标题栏的 backdrop 生效。
    void apply_transparency(bool backdrop_applied) noexcept
    {
        const auto scope = narrower_scope(config_.window_behavior.backdrop_scope, config_.background.scope);
        const bool transparent = backdrop_applied && scope != config::surface_scope::title;
        renderer_.set_transparent_background(transparent);
        LOG2("window backdrop scope=%d transparent=%d", static_cast<int>(scope), transparent ? 1 : 0);
    }

    void apply_window_frame(HWND hwnd) noexcept
    {
        if (config_.window_behavior.shadow)
        {
            return;
        }
        const int policy = 1;                                            // DWMNCRP_DISABLED
        (void)::DwmSetWindowAttribute(hwnd, 2, &policy, sizeof(policy)); // DWMWA_NCRENDERING_POLICY
    }

    // 窗口透明度同样受范围约束：
    //   all     -> 整窗 layered alpha；
    //   content -> 只给内容区画半透明清屏色，标题栏保持系统默认；
    //   title   -> 只给客户区画半透明清屏色（标题栏本身由系统合成）。
    void apply_window_opacity(HWND hwnd) noexcept
    {
        const auto opacity = config_.window_behavior.opacity;
        const auto scope = config_.window_behavior.opacity_scope;
        // 窗口创建时已带 WS_EX_LAYERED（基于 window.opacity，见 real_window_source）。
        const bool layered = (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
        if (scope != config::surface_scope::all)
        {
            // 系统没有“只对标题栏/只对内容区”的窗口透明度属性；保持整窗
            // 不透明，避免把标题栏一起淡化。
            if (layered)
            {
                (void)::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
            }
            LOG2("window opacity scope=%d not applied", static_cast<int>(scope));
            return;
        }
        if (!layered)
        {
            LOG2("window opacity disabled (255)");
            return;
        }
        const auto result = ::SetLayeredWindowAttributes(hwnd, 0, opacity, LWA_ALPHA);
        LOG2("window opacity=%u layered=%d error=%u", static_cast<unsigned>(opacity), result ? 1 : 0, ::GetLastError());
    }

    void apply_window_appearance() noexcept
    {
        const auto hwnd = window_.handle();
        BOOL dark = resolved_dark() ? TRUE : FALSE;
        (void)::DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        apply_transparency(apply_backdrop(hwnd));
        apply_window_frame(hwnd);
        apply_window_opacity(hwnd);
    }

    [[nodiscard]] bool has_selection() const noexcept
    {
        // 选区可能只存在于窗口的虚拟坐标里（滚动到历史时 console_state 只能
        // 表示可见行，无法承载历史行），复制必须两处都看。
        return virtual_selection_.active || context_.state().selection().active;
    }

    void clear_selections() noexcept
    {
        context_.state().clear_selection();
        virtual_selection_.active = false;
    }

    [[nodiscard]] bool copy_selection_or_interrupt() noexcept
    {
        if (context_.screen().alternate_active())
        {
            return false;
        }
        if (has_selection())
        {
            LOG2("copy shortcut virtual_selection=%d kernel_selection=%d", virtual_selection_.active ? 1 : 0,
                 context_.state().selection().active ? 1 : 0);
            pending_clipboard_ = clipboard_action::copy;
            return true;
        }
        if ((context_.state().input_mode & 0x0001) == 0)
        {
            return false;
        }
        LOG2("processed Ctrl+C input_mode=%x", context_.state().input_mode);
        deliver_ctrl_event(CTRL_C_EVENT);
        return true;
    }
    [[nodiscard]] bool paste_clipboard() noexcept
    {
        if (context_.screen().alternate_active())
        {
            return false;
        }
        pending_clipboard_ = clipboard_action::paste;
        return true;
    }

    void prepare_selection_copy()
    {
        (void)selection_text_into(pending_copy_text_);
        pending_clipboard_ = clipboard_action::copy;
        clear_selections();
    }

    void handle_right_click()
    {
        switch (config_.mouse.right_click)
        {
        case config::right_click_action::automatic:
            if (has_selection())
            {
                prepare_selection_copy();
            }
            else
            {
                pending_clipboard_ = clipboard_action::paste;
            }
            break;
        case config::right_click_action::copy:
            if (has_selection())
            {
                prepare_selection_copy();
            }
            break;
        case config::right_click_action::paste:
            pending_clipboard_ = clipboard_action::paste;
            break;
        case config::right_click_action::none:
            break;
        }
    }

    [[nodiscard]] bool handle_control_shortcut(const window_input_event &event) noexcept
    {
        if (!event.control || event.alt)
        {
            return false;
        }
        // WM_CHAR carries the control code in character and the virtual key in
        // virtual_key; key events only carry the virtual key in character.
        const auto key = event.virtual_key != 0 ? event.virtual_key : event.character;
        switch (key)
        {
        case u'C':
        case u'c':
            return copy_selection_or_interrupt();
        case u'V':
        case u'v':
            return paste_clipboard();
        case VK_CANCEL:
            LOG2("processed Ctrl+Break");
            deliver_ctrl_event(CTRL_BREAK_EVENT);
            return true;
        default:
            return false;
        }
    }

    void handle_resize(const window_input_event &event)
    {
        if (event.size.width <= 0 || event.size.height <= 0)
        {
            return;
        }

        set_client_size(static_cast<std::uint32_t>(event.size.width), static_cast<std::uint32_t>(event.size.height));

        if (!grid_ready_)
        {
            return;
        }

        const auto grid = renderer_.grid_for_client_size(event.size, dpi_);
        const auto columns = static_cast<std::uint16_t>(grid.columns);
        const auto rows = static_cast<std::uint16_t>(grid.rows);
        LOG2("ui grid client=%zux%zu dpi=%u columns=%u rows=%u", static_cast<std::size_t>(event.size.width),
             static_cast<std::size_t>(event.size.height), dpi_, static_cast<unsigned>(columns),
             static_cast<unsigned>(rows));
        if (columns <= 1 || rows <= 1)
        {
            return;
        }
        if (context_.screen().width() == columns && context_.screen().height() == rows)
        {
            return;
        }

        context_.resize(columns, rows);
        api_.on_screen_resize();
        LOG2("console resize after screen=%zux%zu cursor=(%d,%d)", context_.screen().width(),
             context_.screen().height(), context_.screen().cursor_x(), context_.screen().cursor_y());
        consoleinput::window_event resized{};
        resized.size = interop::cell_extent{grid.columns, grid.rows};
        context_.input().push(consoleinput::input_event{resized});
        session_.complete_pending();
        LOG2("console resize done screen=%zux%zu cursor=(%d,%d)", context_.screen().width(), context_.screen().height(),
             context_.screen().cursor_x(), context_.screen().cursor_y());
    }

    bool handle_input(const window_input_event &event)
    {
        LOG3("app input type=%u char=%04x vk=%04x ctrl=%d alt=%d", static_cast<unsigned>(event.type),
             static_cast<unsigned>(event.character), static_cast<unsigned>(event.virtual_key), event.control ? 1 : 0,
             event.alt ? 1 : 0);

        if (event.type == window_input_event::kind::theme)
        {
            apply_app_theme(event.visual_theme);
            return false;
        }
        if (client_exited_.load(std::memory_order_relaxed) &&
            (event.type == window_input_event::kind::key || event.type == window_input_event::kind::text))
        {
            return false;
        }
        if ((event.type == window_input_event::kind::key || event.type == window_input_event::kind::text) &&
            handle_control_shortcut(event))
        {
            return false;
        }
        consoleinput::key_event key{};
        switch (event.type)
        {
        case window_input_event::kind::text: {
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            if (context_.screen().alternate_active() && (event.control || event.alt) &&
                (event.character == u'\b' || event.character == u'\x7f'))
            {
                return false;
            }
            if (vt_input_active() && event.character == u'\b')
            {
                if (event.control)
                {
                    return false;
                }
                push_vt_text(u"\x7f");
                return false;
            }
            if (vt_input_active() && event.character == u'\x7f')
            {
                if (!event.control)
                {
                    push_vt_text(u"\x7f");
                }
                return false;
            }
            if (event.character == u'\x1b')
            {
                return false;
            }
            if (vt_input_active() && event.character == u'\t' && event.shift)
            {
                push_vt_text(u"\x1b[Z");
                return false;
            }
            auto key = consoleinput::key_from_character(event.character);
            if (event.virtual_key != 0)
            {
                key.key = static_cast<consoleinput::virtual_key>(event.virtual_key);
            }

            if (event.scan_code != 0)
            {
                key.scan_code = event.scan_code;
            }
            key.control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) |
                                                           (event.shift ? 0x0010U : 0U) | (event.alt ? 0x0002U : 0U));
            context_.input().push(consoleinput::input_event{key});
            return false;
        }
        case window_input_event::kind::key: {
            if (handle_scrollbar_key(event))
            {
                return false;
            }
            const auto key_code = event.virtual_key;
            if (vt_input_active())
            {
                if (key_code == VK_BACK && event.control)
                {
                    push_vt_text(u"\x08");
                    return false;
                }
                if (key_code == VK_ESCAPE)
                {
                    context_.input().push(consoleinput::input_event{consoleinput::key_event{
                        .character = u'\x1b',
                        .key = static_cast<consoleinput::virtual_key>(VK_ESCAPE),
                        .key_down = true,
                    }});
                    context_.input().push(consoleinput::input_event{consoleinput::key_event{
                        .key = static_cast<consoleinput::virtual_key>(VK_ESCAPE),
                        .key_down = false,
                    }});
                    return false;
                }
                const auto sequence = vt_key_sequence(key_code, event.character, event.control, event.shift, event.alt);
                if (!sequence.empty())
                {
                    push_vt_text(sequence);
                    return false;
                }
                if (event.control && !event.alt && key_code >= u'A' && key_code <= u'Z')
                {
                    const char16_t control_character = static_cast<char16_t>(key_code - u'A' + 1);
                    push_vt_text(std::u16string_view{&control_character, 1});
                    return false;
                }
            }
            if (!event.control && !event.alt)
            {
                scrollbar_focused_ = false;
            }
            key = consoleinput::key_event{
                .key = static_cast<consoleinput::virtual_key>(key_code),
                .control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) |
                                                            (event.shift ? 0x0010U : 0U) | (event.alt ? 0x0002U : 0U)),
            };
            if (event.control && key_code >= u'A' && key_code <= u'Z')
            {
                key.character = static_cast<char16_t>(key_code - u'A' + 1);
            }
            context_.input().push(consoleinput::input_event{key});
            return false;
        }
        case window_input_event::kind::mouse:
            update_scrollbar_hover(event);
            if (handle_scrollbar_mouse(event))
            {
                return false;
            }
            if (event.button == window_input_event::mouse_button::left)
            {
                if (quick_edit_active())
                {
                    update_selection(event);
                }
            }
            else if (quick_edit_active() && !event.button_down && !event.moved)
            {
                // 右键：有选区则复制并清除，否则粘贴。
                // 只在"松开且未拖动"时动作，避免拖动中被当成点击。
                if (event.button == window_input_event::mouse_button::right)
                {
                    handle_right_click();
                }
                else if (event.button == window_input_event::mouse_button::middle && config_.mouse.middle_click_paste)
                {
                    pending_clipboard_ = clipboard_action::paste;
                }
            }
            forward_mouse(event);
            return false;
        case window_input_event::kind::commit:
            composition_.clear();
            // 定稿文本仍走输出通道：改走输入队列会与字符消息重复（实测 abcabc）。
            LOG2("tsf commit len=%zu", event.text.size());
            // 定稿文本是输入：与敲入的字符走同一条输入队列。
            push_vt_text(std::u16string_view{event.text.data(), event.text.size()});
            return false;
        case window_input_event::kind::dpi:
            dpi_ = event.dpi;
            handle_resize(event);
            renderer_.request_redraw();
            return false;
        case window_input_event::kind::resize:
            handle_resize(event);
            renderer_.request_redraw();
            return false;
        case window_input_event::kind::timer:
            (void)handle_scroll_timer();
            return false;
        case window_input_event::kind::close:
            // 用户关闭窗口：控制台线程的主循环等的是 quit_event_，这里直接置位，
            // 不必把 closed 一路传回去再处理。
            LOG2("app window closed; stopping console loop");
            quit_event_.set();
            return true;
        case window_input_event::kind::composition:
            composition_.assign(event.text.begin(), event.text.end());
            LOG2("composition text len=%zu", composition_.size());
            return false;
        case window_input_event::kind::focus:
            focused_ = event.focused;
            if (!focused_)
            {
                composition_.clear();
                scrollbar_focused_ = false;
                dragging_scrollbar_ = false;
                stop_scroll_repeat();
            }
            submit_view();
            return false;
        }
        return false;
    }

    [[nodiscard]] bool vt_input_active() const noexcept
    {
        return (context_.state().input_mode & 0x0200) != 0;
    }

    void push_vt_text(std::u16string_view text)
    {
        if (text.empty())
        {
            return;
        }
        consoleinput::input_event event;
        event.reset(consoleinput::input_event_type::text);
        event.text().assign(text.begin(), text.end());
        context_.input().push(std::move(event));
    }

  private:
    // VT key-sequence helpers shared by vt_key_sequence. Static members instead of
    // closures so the key switch carries no captured state.

    [[nodiscard]] static utility::raw_u16string vt_key_with_parameters(int code, char16_t final, bool tilde,
                                                                       int modifiers)
    {
        utility::raw_u16string text;
        text.push_back(u'\x1b');
        text.push_back(u'[');
        utility::append_integer(text, code);
        if (modifiers != 1)
        {
            text.push_back(u';');
            utility::append_integer(text, modifiers);
        }
        text.push_back(final);
        if (tilde)
        {
            text.push_back(u'~');
        }
        return text;
    }

    [[nodiscard]] static utility::raw_u16string vt_cursor_key(char16_t final, int modifiers)
    {
        if (modifiers == 1)
        {
            return utility::raw_u16string{u'\x1b', u'[', final};
        }
        return vt_key_with_parameters(1, final, false, modifiers);
    }

    [[nodiscard]] static utility::raw_u16string vt_key_sequence(std::uint16_t key, char16_t character, bool control,
                                                                bool shift, bool alt)
    {
        if (alt && !control)
        {
            if (character >= u' ' && character <= u'~')
            {
                return utility::raw_u16string{u'\x1b', character};
            }
            if (key >= u'A' && key <= u'Z')
            {
                return utility::raw_u16string{u'\x1b', static_cast<char16_t>(shift ? key : key - u'A' + u'a')};
            }
        }
        const auto modifiers = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (control ? 4 : 0);

        switch (key)
        {
        case VK_UP:
            return vt_cursor_key(u'A', modifiers);
        case VK_DOWN:
            return vt_cursor_key(u'B', modifiers);
        case VK_RIGHT:
            return vt_cursor_key(u'C', modifiers);
        case VK_LEFT:
            return vt_cursor_key(u'D', modifiers);
        case VK_HOME:
            return vt_cursor_key(u'H', modifiers);
        case VK_END:
            return vt_cursor_key(u'F', modifiers);
        case VK_INSERT:
            return vt_key_with_parameters(2, u'~', false, modifiers);
        case VK_DELETE:
            return vt_key_with_parameters(3, u'~', false, modifiers);
        case VK_PRIOR:
            return vt_key_with_parameters(5, u'~', false, modifiers);
        case VK_NEXT:
            return vt_key_with_parameters(6, u'~', false, modifiers);
        case VK_F1:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'P'}
                                  : vt_key_with_parameters(1, u'P', false, modifiers);
        case VK_F2:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'Q'}
                                  : vt_key_with_parameters(1, u'Q', false, modifiers);
        case VK_F3:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'R'}
                                  : vt_key_with_parameters(1, u'R', false, modifiers);
        case VK_F4:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'S'}
                                  : vt_key_with_parameters(1, u'S', false, modifiers);
        case VK_F5:
            return vt_key_with_parameters(15, u'~', false, modifiers);
        case VK_F6:
            return vt_key_with_parameters(17, u'~', false, modifiers);
        case VK_F7:
            return vt_key_with_parameters(18, u'~', false, modifiers);
        case VK_F8:
            return vt_key_with_parameters(19, u'~', false, modifiers);
        case VK_F9:
            return vt_key_with_parameters(20, u'~', false, modifiers);
        case VK_F10:
            return vt_key_with_parameters(21, u'~', false, modifiers);
        case VK_F11:
            return vt_key_with_parameters(23, u'~', false, modifiers);
        case VK_F12:
            return vt_key_with_parameters(24, u'~', false, modifiers);
        default:
            return {};
        }
    }

    [[nodiscard]] bool vt_mouse_active() const noexcept
    {
        return (context_.state().input_mode & 0x0200) != 0 && context_.state().mouse_tracking() &&
               context_.state().private_modes.test(1006);
    }

    void push_vt_mouse(int x, int y, std::uint32_t buttons, bool moved, bool wheel_event, int wheel_delta)
    {
        int code = 3;
        bool release = false;
        if (wheel_event)
        {
            code = wheel_delta > 0 ? 64 : 65;
        }
        else if (moved)
        {
            code = 32;
            if ((buttons & 0x0001u) != 0)
                code += 0;
            else if ((buttons & 0x0004u) != 0)
                code += 1;
            else if ((buttons & 0x0002u) != 0)
                code += 2;
            else
                code += 3;
        }
        else if ((buttons & 0x0001u) != 0)
        {
            code = 0;
        }
        else if ((buttons & 0x0004u) != 0)
        {
            code = 1;
        }
        else if ((buttons & 0x0002u) != 0)
        {
            code = 2;
        }
        else
        {
            release = true;
        }
        if ((::GetKeyState(VK_SHIFT) & 0x8000) != 0)
            code += 4;
        if ((::GetKeyState(VK_MENU) & 0x8000) != 0)
            code += 8;
        if ((::GetKeyState(VK_CONTROL) & 0x8000) != 0)
            code += 16;

        utility::raw_u16string sequence;
        sequence.push_back(u'\x1b');
        sequence.push_back(u'[');
        sequence.push_back(u'<');
        utility::append_integer(sequence, code);
        sequence.push_back(u';');
        utility::append_integer(sequence, x + 1);
        sequence.push_back(u';');
        utility::append_integer(sequence, y + 1);
        sequence.push_back(release ? u'm' : u'M');
        context_.input().push(consoleinput::input_event{std::move(sequence)});
    }

    void forward_mouse(const window_input_event &event)
    {
        if (!event.moved)
        {
            LOG2("mouse button=%d down=%d x=%d y=%d mode=%x tracking=%d alt=%d", static_cast<int>(event.button),
                 event.button_down ? 1 : 0, event.mouse_x, event.mouse_y, context_.state().input_mode,
                 context_.state().mouse_tracking() ? 1 : 0, context_.screen().alternate_active() ? 1 : 0);
        }
        if (event.wheel_delta != 0)
        {
            if (context_.screen().alternate_active() && vt_mouse_active())
            {
                RECT client{};
                if (::GetClientRect(window_.handle(), &client) == TRUE && client.right > 0 && client.bottom > 0)
                {
                    const auto columns = context_.screen().width();
                    const auto rows = context_.screen().height();
                    const auto [cell_x, cell_y] = cell_at_mouse(event, columns, rows);
                    push_vt_mouse(static_cast<int>(cell_x), static_cast<int>(cell_y), 0, false, true,
                                  event.wheel_delta);
                    return;
                }
            }
            LOG2("wheel delta=%d alternate=%d", event.wheel_delta, context_.screen().alternate_active() ? 1 : 0);
            if (!context_.screen().alternate_active())
            {
                renderer_.scroll_by_wheel(event.wheel_delta);
                return;
            }
            context_.input().push(consoleinput::input_event{consoleinput::mouse_event{
                .x = 0,
                .y = 0,
                .button_state = static_cast<std::uint32_t>(static_cast<std::uint16_t>(event.wheel_delta)) << 16,
                .event_flags = 0x0004U,
            }});
            return;
        }
        if ((context_.state().input_mode & 0x0010) == 0 && !context_.state().mouse_tracking())
        {
            return;
        }

        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto client_width = static_cast<std::size_t>(client.right - client.left);
        const auto client_height = static_cast<std::size_t>(client.bottom - client.top);
        if (client_width == 0 || client_height == 0)
        {
            return;
        }

        const auto columns = context_.screen().width();
        const auto rows = context_.screen().height();
        const auto [cell_x, cell_y] = cell_at_mouse(event, columns, rows);

        std::uint32_t buttons = 0;
        if (event.button_down)
        {
            switch (event.button)
            {
            case window_input_event::mouse_button::left:
                buttons = 0x0001;
                break;
            case window_input_event::mouse_button::right:
                buttons = 0x0002;
                break;
            case window_input_event::mouse_button::middle:
                buttons = 0x0004;
                break;
            }
        }

        if (vt_mouse_active())
        {
            push_vt_mouse(static_cast<int>(cell_x), static_cast<int>(cell_y), buttons, event.moved, false, 0);
            return;
        }

        context_.input().push(consoleinput::input_event{consoleinput::mouse_event{
            .x = static_cast<std::int32_t>(cell_x),
            .y = static_cast<std::int32_t>(cell_y),
            .button_state = buttons,
            .event_flags = event.moved ? 0x0001U : 0U,
        }});
    }

    void update_scrollbar_hover(const window_input_event &event)
    {
        bool hovered = false;
        RECT client{};
        const auto width = (::GetClientRect(window_.handle(), &client) == TRUE) ? client.right - client.left : 0;
        if (context_.screen().history_size() != 0 && !context_.screen().alternate_active() && width > 0)
        {
            hovered = event.mouse_x >= 0 && event.mouse_y >= 0 && event.mouse_x >= width - 20 &&
                      event.mouse_y < client.bottom;
        }
        if (dragging_scrollbar_)
        {
            hovered = true;
        }
        if (hovered != scrollbar_hovered_)
        {
            scrollbar_hovered_ = hovered;
            LOG2("scrollbar hover=%d x=%d width=%d", hovered ? 1 : 0, event.mouse_x, width);
            submit_view(false);
        }
    }

    enum class scroll_repeat_action
    {
        none,
        line_up,
        line_down,
        page_up,
        page_down,
    };

    void start_scroll_repeat(scroll_repeat_action action)
    {
        repeat_action_ = action;
        repeat_started_ = ::GetTickCount64();
        if (repeat_timer_ == 0)
        {
            repeat_timer_ = ::SetTimer(window_.handle(), 1, 80, nullptr);
        }
    }

    void stop_scroll_repeat()
    {
        repeat_action_ = scroll_repeat_action::none;
        if (repeat_timer_ != 0)
        {
            (void)::KillTimer(window_.handle(), repeat_timer_);
            repeat_timer_ = 0;
        }
    }

    bool handle_scroll_timer()
    {
        if (repeat_action_ == scroll_repeat_action::none || context_.screen().alternate_active() ||
            ::GetTickCount64() - repeat_started_ < 400)
        {
            return false;
        }
        switch (repeat_action_)
        {
        case scroll_repeat_action::line_up:
            renderer_.scroll_by_rows(1.0);
            return true;
        case scroll_repeat_action::line_down:
            renderer_.scroll_by_rows(-1.0);
            return true;
        case scroll_repeat_action::page_up:
            renderer_.scroll_by_rows(static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1)));
            return true;
        case scroll_repeat_action::page_down:
            renderer_.scroll_by_rows(-static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1)));
            return true;
        default:
            return false;
        }
    }

    bool handle_scrollbar_mouse(const window_input_event &event)
    {
        if (context_.screen().alternate_active())
        {
            dragging_scrollbar_ = false;
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            return false;
        }
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE || client.bottom <= 0 || client.right <= 0)
        {
            dragging_scrollbar_ = false;
            return false;
        }
        const auto history = context_.screen().history_size();
        if (event.button == window_input_event::mouse_button::left && !event.moved && !event.button_down)
        {
            renderer_.set_scrollbar_arrow_pressed(-1);
            stop_scroll_repeat();
        }
        if (history == 0)
        {
            dragging_scrollbar_ = false;
            if (event.button == window_input_event::mouse_button::left && !event.moved && event.button_down)
            {
                scrollbar_focused_ = false;
            }
            return false;
        }
        if (event.wheel_delta != 0)
        {
            return false;
        }

        const auto scale = static_cast<float>(dpi_) / 96.0f;
        const auto width = static_cast<float>(client.right - client.left);
        const auto height = static_cast<float>(client.bottom);
        const auto bar_width = scrollbar::default_width * scale;
        const auto rows = std::max<std::size_t>(renderer_.grid_rows(), 1);
        const auto scroll_row = std::min(renderer_.scroll_row(), history);
        const auto top = static_cast<double>(history - scroll_row);
        const scrollbar::state state{interop::to_virtual_row_count(history + rows), interop::to_row_count(rows), top};
        const auto geometry =
            scrollbar::compute(width - bar_width, 0.0f, bar_width, height, state, scrollbar::track_inset * scale);
        const auto mouse_x = static_cast<float>(event.mouse_x);
        const auto mouse_y = static_cast<float>(event.mouse_y);
        const auto hit = scrollbar::hit_test(geometry, mouse_x, mouse_y);
        const bool over = hit != scrollbar::hit_target::none;

        if (event.button == window_input_event::mouse_button::left && !event.moved && event.button_down)
        {
            if (!over)
            {
                scrollbar_focused_ = false;
                dragging_scrollbar_ = false;
                stop_scroll_repeat();
                return false;
            }
            scrollbar_focused_ = true;
            if (hit == scrollbar::hit_target::thumb)
            {
                dragging_scrollbar_ = true;
                drag_last_y_ = event.mouse_y;
                stop_scroll_repeat();
                return true;
            }
            if (hit == scrollbar::hit_target::arrow_up)
            {
                renderer_.set_scrollbar_arrow_pressed(0);
                renderer_.scroll_by_rows(1.0);
                start_scroll_repeat(scroll_repeat_action::line_up);
                return true;
            }
            if (hit == scrollbar::hit_target::arrow_down)
            {
                renderer_.set_scrollbar_arrow_pressed(1);
                renderer_.scroll_by_rows(-1.0);
                start_scroll_repeat(scroll_repeat_action::line_down);
                return true;
            }
            if (event.shift)
            {
                const auto travel = std::max(1.0f, geometry.track_height - geometry.thumb_height);
                const auto fraction =
                    std::clamp((mouse_y - geometry.track_y - geometry.thumb_height * 0.5f) / travel, 0.0f, 1.0f);
                const auto jump_top = static_cast<double>(fraction) * static_cast<double>(history);
                const auto jump_row = static_cast<std::size_t>(std::llround(static_cast<double>(history) - jump_top));
                renderer_.set_scroll_row(interop::to_virtual_row_index(std::min(jump_row, history)));
                stop_scroll_repeat();
                return true;
            }
            if (hit == scrollbar::hit_target::above_thumb)
            {
                renderer_.scroll_by_rows(static_cast<double>(rows));
                start_scroll_repeat(scroll_repeat_action::page_up);
                return true;
            }
            if (hit == scrollbar::hit_target::below_thumb)
            {
                renderer_.scroll_by_rows(-static_cast<double>(rows));
                start_scroll_repeat(scroll_repeat_action::page_down);
                return true;
            }
            return true;
        }

        if (dragging_scrollbar_)
        {
            if (!event.button_down)
            {
                dragging_scrollbar_ = false;
                update_scrollbar_hover(event);
            }
            else if (event.moved)
            {
                const auto delta = drag_last_y_ - event.mouse_y;
                drag_last_y_ = event.mouse_y;
                if (delta != 0)
                {
                    renderer_.scroll_by_drag_pixels(delta);
                }
            }
            return true;
        }
        return over;
    }

    bool handle_scrollbar_key(const window_input_event &event)
    {
        if (!scrollbar_focused_ || event.control || event.alt || context_.screen().history_size() == 0 ||
            context_.screen().alternate_active())
        {
            return false;
        }
        const auto rows = static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1));
        const auto key_code = event.virtual_key;
        switch (key_code)
        {
        case VK_UP:
            renderer_.scroll_by_rows(1.0);
            return true;
        case VK_DOWN:
            renderer_.scroll_by_rows(-1.0);
            return true;
        case VK_PRIOR:
            renderer_.scroll_by_rows(rows);
            return true;
        case VK_NEXT:
            renderer_.scroll_by_rows(-rows);
            return true;
        case VK_HOME:
            renderer_.set_scroll_row(interop::to_virtual_row_index(context_.screen().history_size()));
            return true;
        case VK_END:
            renderer_.set_scroll_row(0);
            return true;
        default:
            return false;
        }
    }

    // QuickEdit：没有 VT 鼠标跟踪时才由本端处理选区与右键粘贴。
    // ENABLE_QUICK_EDIT_MODE 打开、或根本没有鼠标输入时成立。
    [[nodiscard]] bool quick_edit_active() const noexcept
    {
        return !vt_mouse_active() &&
               ((context_.state().input_mode & 0x0040) != 0 || (context_.state().input_mode & 0x0010) == 0);
    }

    [[nodiscard]] interop::cell_position cell_at_mouse(const window_input_event &event, interop::column_count columns,
                                                       interop::row_count rows)
    {
        assert(columns != 0 && rows != 0);
        const auto layout = renderer_.presented_layout(dpi_);
        const auto cell = layout.cell_at(static_cast<float>(std::max<int>(0, event.mouse_x)),
                                         static_cast<float>(std::max<int>(0, event.mouse_y)));
        return {std::min<std::int32_t>(static_cast<std::int32_t>(columns) - 1, cell.x),
                std::min<std::int32_t>(static_cast<std::int32_t>(rows) - 1, cell.y)};
    }

    void update_selection(const window_input_event &event)
    {
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto client_width = static_cast<std::size_t>(client.right - client.left);
        const auto client_height = static_cast<std::size_t>(client.bottom - client.top);
        if (client_width == 0 || client_height == 0)
        {
            return;
        }

        const auto columns = context_.screen().width();
        const auto rows = context_.screen().height();
        const auto [cell_x, cell_y] = cell_at_mouse(event, columns, rows);
        const auto presented = renderer_.presented_scroll();
        const auto scroll_row = std::min(presented.row, presented.history);
        const auto view_top = presented.history - scroll_row;
        const auto virtual_y =
            std::min<std::size_t>(static_cast<std::size_t>(presented.history) + rows - 1, view_top + cell_y);

        if (event.button_down && !event.moved && !selecting_)
        {
            const auto now = ::GetTickCount64();
            const bool same = cell_x == last_click_x_ && cell_y == last_click_y_ &&
                              now - last_click_time_ <= static_cast<std::uint64_t>(::GetDoubleClickTime());
            click_count_ = same ? click_count_ + 1 : 1;
            last_click_time_ = now;
            last_click_x_ = interop::to_column_count(static_cast<std::size_t>(cell_x));
            last_click_y_ = interop::to_row_count(static_cast<std::size_t>(cell_y));
            if (click_count_ == 2)
            {
                select_word(cell_x, virtual_y);
                return;
            }
            if (click_count_ >= 3)
            {
                virtual_selection_ = {.active = true,
                                      .mode = corehost::console::selection_mode::line,
                                      .anchor_x = 0,
                                      .anchor_y = interop::to_virtual_row_index(virtual_y),
                                      .caret_x = interop::to_column_count(columns - 1),
                                      .caret_y = interop::to_virtual_row_index(virtual_y)};
                sync_selection_to_kernel();
                click_count_ = 0;
                return;
            }
            virtual_selection_ = {.active = false,
                                  .mode = corehost::console::selection_mode::text,
                                  .anchor_x = interop::to_column_count(cell_x),
                                  .anchor_y = interop::to_virtual_row_index(virtual_y),
                                  .caret_x = interop::to_column_count(cell_x),
                                  .caret_y = interop::to_virtual_row_index(virtual_y)};
            selection_anchor_pixel_x_ = event.mouse_x;
            selecting_ = true;
            sync_selection_to_kernel();
        }
        if (!event.button_down)
        {
            selecting_ = false;
        }
        if (selecting_ && event.moved)
        {
            const auto layout = renderer_.presented_layout(dpi_);
            const auto cell_width = std::max(1, static_cast<int>(std::ceil(layout.cell_width())));
            const auto threshold = (cell_width + 1) / 2;
            const auto distance = std::abs(static_cast<int>(event.mouse_x) - selection_anchor_pixel_x_);
            virtual_selection_.active = distance >= threshold;
            virtual_selection_.mode = corehost::console::selection_mode::text;
            if (distance < cell_width)
            {
                virtual_selection_.caret_x = virtual_selection_.anchor_x;
                virtual_selection_.caret_y = virtual_selection_.anchor_y;
            }
            else
            {
                virtual_selection_.caret_x = interop::to_column_count(cell_x);
                virtual_selection_.caret_y = interop::to_virtual_row_index(virtual_y);
            }
            sync_selection_to_kernel();
        }
    }

    void sync_selection_to_kernel()
    {
        const auto history = context_.screen().history_size();
        if (virtual_selection_.active && virtual_selection_.anchor_y >= history &&
            virtual_selection_.caret_y >= history)
        {
            context_.state().set_selection(virtual_selection_.anchor_x, virtual_selection_.anchor_y - history,
                                           virtual_selection_.caret_x, virtual_selection_.caret_y - history,
                                           context_.screen().width(), context_.screen().height(),
                                           virtual_selection_.mode);
        }
        else
        {
            context_.state().clear_selection();
        }
    }

    void deliver_ctrl_event(DWORD event) noexcept
    {
        LOG2("deliver ctrl event=%u processes=%zu", event, processes_.size());
        session_.cancel_pending_api();
        control_.deliver(processes_, event, window_.handle());
    }

    // A cell is part of a word when it exists and is not blank. Member helpers so
    // select_word carries no captured state.
    [[nodiscard]] bool is_word_at(std::size_t column, std::size_t virtual_y, std::size_t history) const noexcept
    {
        if (virtual_y < history)
        {
            const auto line = context_.screen().history_line(virtual_y);
            const auto cell = column < line.size() ? line[column] : screen::cell::blank(screen::default_cell_style);
            return !cell.is_blank() && cell.primary() != u' ';
        }
        const auto cell = context_.screen().at(column, virtual_y - history);
        return !cell.is_blank() && cell.primary() != u' ';
    }

    void select_word(std::size_t x, std::size_t virtual_y)
    {
        const auto columns = context_.screen().width();
        const auto history = context_.screen().history_size();
        if (!is_word_at(x, virtual_y, history))
        {
            return;
        }
        auto begin = x;
        auto end = x;
        while (begin > 0 && is_word_at(begin - 1, virtual_y, history))
        {
            --begin;
        }
        while (end + 1 < columns && is_word_at(end + 1, virtual_y, history))
        {
            ++end;
        }
        virtual_selection_ = {.active = true,
                              .mode = corehost::console::selection_mode::text,
                              .anchor_x = interop::to_column_count(begin),
                              .anchor_y = interop::to_virtual_row_index(virtual_y),
                              .caret_x = interop::to_column_count(end),
                              .caret_y = interop::to_virtual_row_index(virtual_y)};
        sync_selection_to_kernel();
    }

    // 锁内：把选区文本取出来（纯内存）。写剪贴板在锁外做，见 commit_copy。
    // The caller owns the buffer so repeated copies retain its capacity.
    bool selection_text_into(std::u16string &text)
    {
        text.clear();
        if (virtual_selection_.active)
        {
            // 选区包含历史行：console_state 只描述可见区，必须用窗口的虚拟坐标取文本。
            console::selection_text_into(context_.screen(), virtual_selection_, text);
        }
        else if (context_.state().selection().active)
        {
            context_.state().selected_text_into(context_.screen(), text);
        }
        else
        {
            return false;
        }
        if (text.empty())
        {
            LOG2("copy shortcut produced empty text");
            return false;
        }
        LOG2("copy shortcut text length=%zu", text.size());
        return true;
    }

    // 锁外：真正的剪贴板写入。OpenClipboard 会被其它进程阻塞，不能在锁内。
    bool commit_copy(const std::u16string &text)
    {
        return clipboard_.copy_text(window_.handle(), text);
    }

    // 锁外：读剪贴板。OpenClipboard 会因其它进程占用而阻塞任意长，不能在锁内。
    [[nodiscard]] std::optional<std::u16string> read_clipboard()
    {
        return clipboard_.read_text(window_.handle(), context_.screen().width() * context_.screen().height(), false);
    }

    // 锁内：把剪贴板文本展开成按键事件喂进输入队列（纯内存）。
    void apply_clipboard_text(const std::u16string &text)
    {
        clear_selections();
        for (const auto character : text)
        {
            context_.input().push(consoleinput::input_event{consoleinput::key_from_text_character(character)});
        }
    }

    // 渲染线程调用：持控制台锁把最新状态增量同步进渲染器自己的镜像。
    // 这是唯一的跨线程读取点；锁内只做行复制，不做字形解析或 GPU 工作。
    // UIA 的滚动动作落到真实渲染器（正数 = 向历史滚动）。
    static void uia_scroll_rows(void *context, double rows)
    {
        static_cast<real_window_app *>(context)->renderer_.scroll_by_rows(rows);
    }

    // UIA 的选区落到控制台状态。坐标是"历史 + 可见行"的虚拟行号，
    // console_state 只描述可见区，因此历史部分被夹到第 0 行。
    static void uia_select(void *context, std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x,
                           std::size_t caret_y)
    {
        auto *self = static_cast<real_window_app *>(context);
        const auto history = self->context_.screen().history_size();
        self->select_cells(anchor_x, anchor_y > history ? anchor_y - history : 0, caret_x,
                           caret_y > history ? caret_y - history : 0);
    }

    bool sync_renderer_view(renderer_view &view)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        auto &screen = context_.screen();
        auto &state = context_.state();
        LOG2("provider screen=%zux%zu cursor=(%d,%d)", screen.width(), screen.height(), screen.cursor_x(),
             screen.cursor_y());

        const bool scrolled = screen.take_scroll_up() != 0;
        const bool alternate_changed = state.output.alternate_changed;
        state.output.alternate_changed = false;
        const bool viewport_changed = state.output.take_viewport_changed();
        (void)state.output.take_cursor_changed();
        (void)state.output.take_cursor_attributes_changed();
        const bool scrollback_cleared = state.output.take_scrollback_cleared();

        renderer_sync_input input;
        input.screen = &screen;
        input.state = &state;
        input.force_full = scrolled || alternate_changed || viewport_changed;
        input.scrollback_cleared = scrollback_cleared;
        input.composition = std::u16string_view{composition_.data(), composition_.size()};
        input.focused = focused_;
        input.client_size = interop::unpack_window_extent(client_size_.load(std::memory_order_relaxed));
        input.selection_override = virtual_selection_.active ? &virtual_selection_ : nullptr;

        const bool changed = view.sync_from(input);
        view.set_scrollbar_hovered(scrollbar_hovered_);
        screen.clear_damage();
        if (changed)
        {
            LOG2("renderer sync changed epoch=%llu full=%d scroll=%d alt=%d viewport=%d cleared=%d",
                 static_cast<unsigned long long>(shared_.damage_epoch()), input.force_full ? 1 : 0, scrolled ? 1 : 0,
                 alternate_changed ? 1 : 0, viewport_changed ? 1 : 0, scrollback_cleared ? 1 : 0);
        }
        return changed;
    }

    // 前提：调用方已持有 shared_.lock()（SRWLock 不可递归，这里不再加锁）。
  public:
    bool provide(renderer_view &view)
    {
        return sync_renderer_view(view);
    }

  private:
    void set_client_size(std::uint32_t width, std::uint32_t height) noexcept
    {
        assert(width <= std::numeric_limits<interop::window_dimension>::max());
        assert(height <= std::numeric_limits<interop::window_dimension>::max());
        client_size_.store(
            interop::pack_window_extent(interop::window_extent{static_cast<interop::window_dimension>(width),
                                                               static_cast<interop::window_dimension>(height)}),
            std::memory_order_relaxed);
        renderer_.request_redraw();
    }
    void submit_view(bool notify_text_change = true)
    {
        const auto bell_count = context_.state().bell_count;
        if (bell_count != bell_count_)
        {
            bell_count_ = bell_count;
            window_.notify_bell(config_.bell.mode);
        }

        if (!config_.title.force_corehost)
        {
            auto &state = context_.state();
            if (exit_notice_printed_)
            {
                // 客户端退出但窗口保留：标题已经写成退出信息。客户端退出时
                // 常会再发 OSC 0 清空标题（edit.exe 实测如此），若继续跟随
                // state.title，退出信息会一闪而过变成空白。消费掉这个增量。
                LOG2("ignored title change after exit notice length=%zu", state.title.size());
                (void)state.output.take_title_changed();
            }
            else if (state.output.take_title_changed())
            {
                LOG2("window title applied length=%zu", state.title.size());
                window_.set_title(state.title);
            }
        }

        const bool alternate = context_.screen().alternate_active();
        if (alternate != alternate_active_)
        {
            alternate_active_ = alternate;
            renderer_.set_scroll_row(0);
            scrollbar_hovered_ = false;
            scrollbar_focused_ = false;
            dragging_scrollbar_ = false;
            stop_scroll_repeat();
        }

        if (config_.accessibility.uia_enable && notify_text_change)
        {
            // UIA 直接读渲染器镜像（见 iomodel.md 阶段 4），不再保留整屏副本；
            // 这里只负责按 epoch 变化通知无障碍客户端"文本变了"。
            const auto epoch = shared_.damage_epoch();
            if (epoch != uia_epoch_ || !uia_text_initialized_)
            {
                uia_epoch_ = epoch;
                uia_text_initialized_ = true;
                if (uia_events_)
                {
                    (void)uia_events_->NotifyTextChanged();
                }
            }
        }

        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == TRUE && context_.screen().width() > 0 &&
            context_.screen().height() > 0)
        {
            const auto cell_width = (client.right - client.left) / static_cast<LONG>(context_.screen().width());
            const auto cell_height = (client.bottom - client.top) / static_cast<LONG>(context_.screen().height());
            const auto cursor = context_.screen().cursor_position();
            RECT caret{static_cast<LONG>(cursor.x) * cell_width, static_cast<LONG>(cursor.y) * cell_height,
                       static_cast<LONG>(cursor.x + 1) * cell_width, static_cast<LONG>(cursor.y + 1) * cell_height};
            POINT origin{0, 0};
            if (::ClientToScreen(window_.handle(), &origin) != FALSE)
            {
                caret.left += origin.x;
                caret.top += origin.y;
                caret.right += origin.x;
                caret.bottom += origin.y;
            }
            window_.set_caret_rect(caret);
        }
    }

    void shutdown() noexcept
    {
        LOG2("app shutdown begin");
        transport_.request_stop();
        if (uia_provider_)
        {
            (void)::UiaDisconnectProvider(uia_provider_.get());
            ::UiaDisconnectAllProviders();
            window_.set_uia_root(nullptr);
            uia_provider_ = nullptr;
            uia_events_ = nullptr;
        }
        session_.stop_and_join();

        renderer_.stop_and_join();

        window_.stop_tsf();
        window_.stop_and_join();
    }

    Transport &transport_;
    // 入口拥有的进程表：Ctrl 投递、api 与 session 都只用它的引用。
    coreio::process_registry &processes_;
    // 必须先于 context_/api_ 声明：它们持有它的引用，且它的析构要晚于它们。
    coreio::input_payload_reader payload_;
    win32::event input_space_event_{win32::create_tag, true, false};
    win32::event quit_event_{win32::create_tag, true, false};
    coreio::condrv_objects objects_;
    coreio::window_endpoint window_endpoint_;
    corehost::console::console_shared_state shared_;
    corehost::console::console_context context_;
    // API 服务由 app 装配（C1 第 2 步）。
    consoleapi::console_api api_;
    conpty::console_session<Transport, coreio::server_connection, real_window_app> session_;
    win32::handle_view server_handle_;
    Control control_;
    Initializer initializer_;
    config::corehost_config config_;
    real_window_source<real_window_app> window_;
    std::u16string title_;
    winrt::com_ptr<IRawElementProviderSimple> uia_provider_;
    winrt::com_ptr<IUiaEvents> uia_events_;
    window_clipboard clipboard_;
    interop::column_count last_click_x_{};
    interop::row_count last_click_y_{};
    std::uint64_t last_click_time_{};
    std::uint64_t bell_count_{};
    std::atomic<std::uint32_t> client_size_{};
    UINT dpi_{96};
    int click_count_{};
    corehost::console::selection_range virtual_selection_{};
    bool selecting_{};
    interop::window_offset selection_anchor_pixel_x_{};
    interop::window_offset drag_last_y_{};
    bool focused_{true};
    bool alternate_active_{};
    bool grid_ready_{};
    bool scrollbar_hovered_{};
    bool scrollbar_focused_{};
    bool dragging_scrollbar_{};
    clipboard_action pending_clipboard_{clipboard_action::none};
    std::u16string pending_copy_text_{};
    scroll_repeat_action repeat_action_{scroll_repeat_action::none};
    UINT_PTR repeat_timer_{};
    ULONGLONG repeat_started_{};
    renderer_view_worker<real_window_app> renderer_;
    utility::raw_u16buffer composition_;
    std::atomic_bool client_exited_{};
    bool server_stopped_{};
    // 退出信息已写入标题：之后不再跟随控制台标题变化。
    bool exit_notice_printed_{};
    bool uia_text_initialized_{};
    std::uint64_t uia_epoch_{};
};

} // namespace corehost::window
