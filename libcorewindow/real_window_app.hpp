#pragma once

#include "libcoreio/condrv_io.hpp"
#include "libcorepty/console_session.hpp"
#include "console_control_transport.hpp"
#include "utility/numeric.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "libcoreio/process_registry.hpp"
#include "libconsole/console_context.hpp"
#include "libvtstate/control.hpp"
#include "libconsole/console_shared_state.hpp"
#include "libconsole/input_focus.hpp"
#include "libconsole/key_input.hpp"
#include "libconsole/mouse_input.hpp"
#include "libcoreio/input_payload.hpp"
#include "libcorepty/console_connect.hpp"
#include "libinterop/dpi.hpp"
#include "window_initializer.hpp"
#include "real_window_source.hpp"
#include "window_scroll_repeat_state.hpp"
#include "window_client_size_state.hpp"
#include "window_composition_input_state.hpp"
#include "window_app_calculations.hpp"
#include "window_selection.hpp"
#include "libcoreui/renderer_composition_state.hpp"
#include "libcoreui/renderer_view_worker.hpp"
#include "window_render_model.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "window_clipboard.hpp"
#include "uia_provider.hpp"
#include "utility/notification.hpp"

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
template <typename Transport, typename Control, typename Initializer>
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
                   input_event,
                   input_space_event_.view(),
                   config.console.text_measurement,
                   config.console.ambiguous_is_wide,
                   console::console_state::terminal_output_mode,
                   static_cast<std::size_t>(std::max<int>(config.scrollback.lines, 0))},
          api_{context_.screen(), context_.state(), context_.input(), objects_,
               window_endpoint_,  processes,        payload_,         console::host_console_surface{}},
          session_{transport_, coreio::server_connection{server}, server, context_, api_, processes, objects_, *this},
          server_handle_{server}, control_{std::move(control)}, initializer_{std::move(initializer)}, config_{config},
          window_{config_, launch, *this}, title_{initial_title.data(), initial_title.size()}, clipboard_{config_},
          renderer_{config_, *this, shared_.damage_event()}
    {
        LOG2("app console config::text_measurement=%d ambiguous_is_wide=%d",
             static_cast<int>(config.console.text_measurement), config.console.ambiguous_is_wide ? 1 : 0);
        context_.state().set_terminal_identity(config_.term.name, config_.term.program, config_.term.program_version);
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

    using dip_point = window_dip_point;

    bool on_window_input(const window_input_event &event)
    {
        bool closed = false;
        clipboard_action action = clipboard_action::none;
        drag_motion_only_ = false;
        const auto mouse = event.type == window_input_event::kind::mouse
                               ? window_app_calculations::mouse_position_dip(event, render_model_.dpi())
                               : dip_point{};

        // Scrollbar drag motion is renderer UI state only. It does not touch the
        // console model, so avoid taking the console lock and avoid waking the
        // renderer through the damage path; scroll_by_drag_pixels() wakes it
        // directly.
        if (event.type == window_input_event::kind::mouse && dragging_scrollbar_ && event.moved && event.button_down)
        {
            const auto delta = drag_last_y_ - mouse.y;
            drag_last_y_ = mouse.y;
            if (delta != 0)
            {
                scroll_by_drag_pixels(delta);
            }
            return false;
        }

        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            closed = handle_input(event, mouse);
            action = pending_clipboard_;
            pending_clipboard_ = clipboard_action::none;
            session_.complete_pending();
            sync_scroll_content(false);
            if (!drag_motion_only_)
            {
                shared_.bump_damage();
                submit_view(event.type != window_input_event::kind::mouse);
            }
            drag_motion_only_ = false;
        }

        // 锁已释放：这里才可以碰剪贴板。
        run_clipboard_action(action);
        return closed;
    }

    void scroll_by_wheel(int delta) noexcept
    {
        render_model_.scroll_by_wheel(delta);
        renderer_.wake();
    }

    void scroll_by_drag_pixels(interop::scroll_render pixels) noexcept
    {
        render_model_.scroll_by_drag_pixels(pixels);
        renderer_.wake();
    }

    void end_scroll_drag() noexcept
    {
        render_model_.end_scroll_drag();
        renderer_.wake();
    }

    void scroll_by_rows(interop::scroll_rows rows) noexcept
    {
        render_model_.scroll_by_rows(rows);
        renderer_.wake();
    }

    void set_scroll_row(interop::virtual_row_index history_row) noexcept
    {
        render_model_.set_scroll_row(history_row);
        renderer_.wake();
    }

    void set_scrollbar_arrow_pressed(int arrow) noexcept
    {
        render_model_.set_scrollbar_arrow_pressed(arrow);
        renderer_.wake();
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
                selection_.text_into(context_, pending_copy_text_);
            }
            if (!pending_copy_text_.empty())
            {
                commit_copy(pending_copy_text_);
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
    // 只有 UIA 的 select 回调会走到这里；UIA 回调固定在窗口线程执行，console_state 归控制台
    // 线程独占，因此必须持控制台锁写入，否则与 handle_input 的写入构成竞态。
    void select_cells(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        selection_.select_virtual_range(context_, anchor_x, anchor_y, caret_x, caret_y,
                                        corehost::console::selection_mode::block);
        shared_.bump_damage();
    }

    void request_stop() noexcept
    {
        quit_event_.set();
        transport_.request_stop();
    }

    void start()
    {
        LOG2("app start window");
        render_model_.initialize(renderer_.initial_metrics());
        // Create the hidden window at zero size. The real client area is set
        // only after the monitor DPI is known.
        window_.set_initial_size(SIZE{0, 0});
        window_.set_initial_title(std::u16string_view{context_.state().title.data(), context_.state().title.size()});
        window_.start();
        const auto dpi = ::GetDpiForWindow(window_.handle());
        assert(dpi != 0);
        render_model_.set_dpi(dpi);
        window_.set_size(window_app_calculations::initial_window_size(
            render_model_.cell_metrics(), static_cast<short>(context_.screen().width()),
            static_cast<short>(context_.screen().height()), dpi));
        LOG2("app window created dpi=%u", dpi);
        {
            const auto client = window_.client_size();
            set_client_size(static_cast<std::uint32_t>(client.cx), static_cast<std::uint32_t>(client.cy), dpi);
        }

        const auto dark = window_app_calculations::resolved_dark(config_, window_.app_theme());
        const auto &scheme = select_color_scheme(config_, dark);
        context_.state().initialize_terminal_colors(console::terminal_colors_from_scheme(scheme));
        render_model_.set_dark(dark);
        const bool backdrop_applied = window_app_calculations::apply_window_appearance(window_.handle(), dark, config_);
        apply_transparency(backdrop_applied);
        window_endpoint_.hwnd = reinterpret_cast<std::uintptr_t>(window_.handle());
        // UI 线程持控制台锁把窗口输入直写进控制台，不再经过 mailbox。
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            const auto initial_grid = render_model_.grid_size();
            if (initial_grid.columns > 1 && initial_grid.rows > 1)
            {
                // 窗口模式不需要 ingress：尺寸与清屏属于 kernel 自身。
                context_.resize(static_cast<std::uint16_t>(initial_grid.columns),
                                static_cast<std::uint16_t>(initial_grid.rows));
            }
            sync_scroll_content(true);
            submit_view(false);
        }
        // 渲染线程自己拉取状态：provider 在控制台锁内同步镜像，damage 事件
        // 是唯一的唤醒信号。
        renderer_.start(window_.handle(), dpi);
        // 等渲染器完成首帧初始化：无限等待，但同时监视 stop，避免渲染器
        // 初始化失败时永久挂起。
        if (!renderer_.wait_for_initial_grid())
        {
            LOG2("renderer never reported a grid; aborting startup");
            return;
        }
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            const auto initial_grid = render_model_.grid_size();
            if (initial_grid.columns > 1 && initial_grid.rows > 1 &&
                (context_.screen().width() != initial_grid.columns || context_.screen().height() != initial_grid.rows))
            {
                context_.resize(static_cast<std::uint16_t>(initial_grid.columns),
                                static_cast<std::uint16_t>(initial_grid.rows));
            }
            sync_scroll_content(true);
        }
        const auto initial_grid = render_model_.grid_size();
        if (initial_grid.columns > 1 && initial_grid.rows > 1)
        {
            const auto minimum =
                window_app_calculations::minimum_window_size(window_.handle(), initial_grid, render_model_.dpi(),
                                                             config::default_min_columns, config::default_min_rows);
            if (minimum)
            {
                window_.set_minimum_track_size(minimum->cx, minimum->cy);
            }
            grid_ready_ = true;
        }
        if (config_.accessibility.uia_enable)
        {
            window_.enable_uia();
        }
        LOG2("app window first grid ready, showing");
        window_.show();
        LOG2("app server start");
        session_.start();
    }

    void report_renderer_failure() noexcept
    {
        if (!renderer_failed_.exchange(true, std::memory_order_acq_rel))
        {
            LOG2("renderer reported runtime failure");
        }
        renderer_failure_event_.set();
    }

    [[nodiscard]] bool renderer_failed() const noexcept
    {
        return renderer_failed_.load(std::memory_order_acquire);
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
        return config::keeps_window_on_client_exit(config_, config::is_abnormal_client_exit(exit_code), has_read_input);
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
                window_app_calculations::append_exit_code_hex(line, exit_code);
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
            window_app_calculations::append_command_line(line, command_line);
            screen.append_line(line, state.default_style, state.measurement, state.ambiguous_is_wide);
            sync_scroll_content(false);
            set_scroll_row(0);
            shared_.bump_damage();
        }

        const auto title = window_app_calculations::client_exit_notice_title(title_, exit_code, unavailable_exit_code);
        LOG2("client exit notice title length=%zu", title.size());
        window_.set_title(title);
    }

    enum class wait_kind : std::uint8_t
    {
        quit,
        server,
        client,
        input_space,
        renderer_failure,
    };

    [[nodiscard]] wait_kind wait_quit()
    {
        const auto result = win32::wait_any(quit_event_, renderer_failure_event_, INFINITE);
        assert(result.signaled());
        return result.index == 0 ? wait_kind::quit : wait_kind::renderer_failure;
    }

    [[nodiscard]] wait_kind wait_quit_server()
    {
        const auto result = win32::wait_any(quit_event_, session_.stopped_event(), renderer_failure_event_, INFINITE);
        assert(result.signaled());
        switch (result.index)
        {
        case 0:
            return wait_kind::quit;
        case 1:
            return wait_kind::server;
        case 2:
            return wait_kind::renderer_failure;
        default:
            std::unreachable();
        }
    }

    [[nodiscard]] wait_kind wait_quit_client(win32::handle_view client_process)
    {
        const auto result = win32::wait_any(quit_event_, client_process, renderer_failure_event_, INFINITE);
        assert(result.signaled());
        switch (result.index)
        {
        case 0:
            return wait_kind::quit;
        case 1:
            return wait_kind::client;
        case 2:
            return wait_kind::renderer_failure;
        default:
            std::unreachable();
        }
    }

    [[nodiscard]] wait_kind wait_quit_server_client(win32::handle_view client_process)
    {
        const auto result =
            win32::wait_any(quit_event_, session_.stopped_event(), client_process, renderer_failure_event_, INFINITE);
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
            return wait_kind::renderer_failure;
        default:
            std::unreachable();
        }
    }

    [[nodiscard]] wait_kind wait_quit_server_client_input(win32::handle_view client_process)
    {
        const auto result = win32::wait_any(quit_event_, session_.stopped_event(), client_process, input_space_event_,
                                            renderer_failure_event_, INFINITE);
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
        case 4:
            return wait_kind::renderer_failure;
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
            if (renderer_failed())
            {
                LOG2("app wait stopped after renderer failure");
                break;
            }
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
            if (kind == wait_kind::renderer_failure)
            {
                LOG2("app wait woke for renderer failure");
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
                if (!client_process.valid() || !config::may_keep_window_on_client_exit(config_))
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
        std::optional<utility::raw_u16string> clipboard_write;
        bool clipboard_read = false;
        std::optional<utility::raw_u16string> notification_title;
        std::optional<utility::raw_u16string> notification_body;
        bool focused = false;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            session_.handle_frame(message, completion);
            if (!context_.input().empty())
            {
                session_.complete_pending();
            }
            if (context_.state().output.take_window_visibility_changed())
            {
                window_.request_window_visibility(context_.state().window_visible);
            }
            if (context_.state().output.take_clipboard_write())
            {
                clipboard_write = std::move(context_.state().clipboard_text);
                context_.state().clipboard_text.clear();
            }
            clipboard_read = context_.state().output.take_clipboard_read();
            if (context_.state().output.take_notification_changed())
            {
                notification_title = std::move(context_.state().notification_title);
                notification_body = std::move(context_.state().notification_body);
                context_.state().notification_title.clear();
                context_.state().notification_body.clear();
            }
            focused = focused_;
            sync_scroll_content(false);
            shared_.bump_damage();
        }

        // 剪贴板 API 可能阻塞，必须在 console lock 外执行。选择由用户配置的
        // clipboard policy 决定是否允许读写。
        if (notification_title && config_.notification.enable &&
            config_.notification.policy == config::clipboard_policy::allow &&
            (!config_.notification.only_when_unfocused || !focused))
        {
            const std::u16string_view title =
                notification_title->empty()
                    ? std::u16string_view{u"CoreHost"}
                    : std::u16string_view{notification_title->data(), notification_title->size()};
            const std::u16string_view body =
                notification_body && !notification_body->empty()
                    ? std::u16string_view{notification_body->data(), notification_body->size()}
                    : std::u16string_view{u""};
            const win32::u16cstring_view body_view =
                body.empty() ? win32::u16cstring_view{u""} : win32::u16cstring_view{body.data(), body.size()};
            notification::send(win32::u16cstring_view{title.data(), title.size()}, body_view, {},
                               config_.notification.sound);
            LOG2("desktop notification title=%zu body=%zu", title.size(), body.size());
        }
        if (clipboard_write)
        {
            if (clipboard_write->empty())
            {
                (void)clipboard_.clear_text(window_.handle());
            }
            else
            {
                (void)clipboard_.copy_text(window_.handle(),
                                           std::u16string_view{clipboard_write->data(), clipboard_write->size()});
            }
            LOG2("OSC 52 clipboard write length=%zu", clipboard_write->size());
        }
        if (clipboard_read)
        {
            std::u16string clipboard_text;
            if (auto value = clipboard_.read_text_for_clipboard_query(window_.handle()))
            {
                clipboard_text = std::move(*value);
            }
            utility::raw_u16string response;
            vtserializer::append_osc52_clipboard_response(response, clipboard_text);
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            context_.input().push(consoleinput::input_event{std::move(response)});
            LOG2("OSC 52 clipboard read length=%zu", clipboard_text.size());
        }
        return true;
    }

  private:
    template <typename>
    friend class real_window_source;
    friend class window_uia_root_state;

    IRawElementProviderSimple *create()
    {
        return install_uia_provider();
    }

    IRawElementProviderSimple *install_uia_provider()
    {
        auto provider = winrt::make<uia_provider>(
            window_.handle(),
            uia_document_target{this, &real_window_app::uia_document_snapshot, &real_window_app::uia_document_metrics},
            uia_scroll_target{this, &real_window_app::uia_scroll_rows, &real_window_app::uia_select,
                              &real_window_app::uia_presented_layout, &real_window_app::uia_presented_scroll});
        return provider.as<IRawElementProviderSimple>().detach();
    }

    void apply_app_theme(winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        const bool dark = window_app_calculations::resolved_dark(config_, theme);
        LOG2("app theme changed dark=%d", dark ? 1 : 0);
        const auto &scheme = select_color_scheme(config_, dark);
        context_.state().apply_terminal_theme(console::terminal_colors_from_scheme(scheme));
        render_model_.set_dark(dark);
        renderer_.wake();
        const bool backdrop_applied = window_app_calculations::apply_window_appearance(window_.handle(), dark, config_);
        apply_transparency(backdrop_applied);
    }

    // DWM 没有“只对标题栏/只对内容区”应用 backdrop 的窗口属性，范围只能通过
    // 清屏色 alpha 表达：content 让内容区透明，all 让整个客户区透明；
    // title 保持不透明，只让系统标题栏的 backdrop 生效。
    void apply_transparency(bool backdrop_applied) noexcept
    {
        const auto scope = window_app_calculations::transparency_scope(config_);
        const bool transparent = window_app_calculations::window_content_transparent(backdrop_applied, config_);
        render_model_.set_transparent(transparent);
        renderer_.wake();
        LOG2("window backdrop scope=%d transparent=%d", static_cast<int>(scope), transparent ? 1 : 0);
    }

    [[nodiscard]] bool copy_selection_or_interrupt() noexcept
    {
        if (context_.screen().alternate_active())
        {
            return false;
        }
        if (selection_.has_selection(context_))
        {
            LOG2("copy shortcut has selection");
            pending_clipboard_ = clipboard_action::copy;
            return true;
        }
        if (!context_.state().processed_input())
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
        selection_.text_into(context_, pending_copy_text_);
        pending_clipboard_ = clipboard_action::copy;
        selection_.clear(context_, window_.handle());
    }

    void handle_right_click()
    {
        switch (config_.mouse.right_click)
        {
        case config::right_click_action::automatic:
            if (selection_.has_selection(context_))
            {
                prepare_selection_copy();
            }
            else
            {
                pending_clipboard_ = clipboard_action::paste;
            }
            break;
        case config::right_click_action::copy:
            if (selection_.has_selection(context_))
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
        if (event.type == window_input_event::kind::key && !event.key_down)
        {
            return false;
        }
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

        const auto dpi = event.type == window_input_event::kind::dpi ? event.dpi : render_model_.dpi();
        set_client_size(static_cast<std::uint32_t>(event.size.width), static_cast<std::uint32_t>(event.size.height),
                        dpi);

        if (!grid_ready_)
        {
            return;
        }

        const auto grid = render_model_.grid_size();
        const auto columns = static_cast<std::uint16_t>(grid.columns);
        const auto rows = static_cast<std::uint16_t>(grid.rows);
        LOG2("ui grid client=%zux%zu dpi=%u columns=%u rows=%u", static_cast<std::size_t>(event.size.width),
             static_cast<std::size_t>(event.size.height), dpi, static_cast<unsigned>(columns),
             static_cast<unsigned>(rows));
        if (columns <= 1 || rows <= 1)
        {
            return;
        }
        if (context_.screen().width() == columns && context_.screen().height() == rows)
        {
            if (event.type == window_input_event::kind::dpi)
            {
                sync_scroll_content(true);
            }
            return;
        }

        context_.resize(columns, rows);
        sync_scroll_content(true);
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

    bool handle_input(const window_input_event &event, dip_point mouse)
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

        switch (event.type)
        {
        case window_input_event::kind::text:
            handle_text_input(event);
            return false;
        case window_input_event::kind::key:
            handle_key_input(event);
            return false;
        case window_input_event::kind::mouse:
            handle_mouse_input(event, mouse);
            return false;
        case window_input_event::kind::commit:
            handle_commit_input(event);
            return false;
        case window_input_event::kind::dpi:
            handle_resize(event);
            shared_.bump_damage();
            return false;
        case window_input_event::kind::resize:
            handle_resize(event);
            return false;
        case window_input_event::kind::timer:
            handle_timer_input();
            return false;
        case window_input_event::kind::close:
            LOG2("app window closed; stopping console loop");
            quit_event_.set();
            return true;
        case window_input_event::kind::composition:
            composition_.assign(std::u16string_view{event.text.data(), event.text.size()});
            LOG2("composition text len=%zu", composition_.text().size());
            return false;
        case window_input_event::kind::focus:
            handle_focus_input(event);
            return false;
        }
        return false;
    }

    [[nodiscard]] std::uint32_t key_control_state(const window_input_event &event) const noexcept
    {
        std::uint32_t state = 0;
        if (event.shift)
        {
            state |= SHIFT_PRESSED;
        }
        if (event.control)
        {
            if ((::GetKeyState(VK_LCONTROL) & 0x8000) != 0)
            {
                state |= LEFT_CTRL_PRESSED;
            }
            if ((::GetKeyState(VK_RCONTROL) & 0x8000) != 0)
            {
                state |= RIGHT_CTRL_PRESSED;
            }
            if ((state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) == 0)
            {
                state |= LEFT_CTRL_PRESSED;
            }
        }
        if (event.alt)
        {
            if ((::GetKeyState(VK_LMENU) & 0x8000) != 0)
            {
                state |= LEFT_ALT_PRESSED;
            }
            if ((::GetKeyState(VK_RMENU) & 0x8000) != 0)
            {
                state |= RIGHT_ALT_PRESSED;
            }
            if ((state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) == 0)
            {
                state |= LEFT_ALT_PRESSED;
            }
        }
        if ((event.scan_code & 0x0100) != 0)
        {
            state |= ENHANCED_KEY;
        }
        if ((::GetKeyState(VK_CAPITAL) & 0x0001) != 0)
        {
            state |= CAPSLOCK_ON;
        }
        if ((::GetKeyState(VK_NUMLOCK) & 0x0001) != 0)
        {
            state |= NUMLOCK_ON;
        }
        if ((::GetKeyState(VK_SCROLL) & 0x0001) != 0)
        {
            state |= SCROLLLOCK_ON;
        }
        return state;
    }

    [[nodiscard]] console::key_input_event key_input_from_window(const window_input_event &event) const noexcept
    {
        console::key_input_event key;
        key.virtual_key = event.virtual_key;
        key.scan_code = static_cast<std::uint16_t>(event.scan_code & 0x00FFu);
        key.character = event.character;
        key.control_state = key_control_state(event);
        key.repeat_count = event.repeat_count;
        key.key_down = event.key_down;
        key.key_repeat = event.key_repeat;
        return key;
    }

    [[nodiscard]] bool try_encode_window_key(const window_input_event &event)
    {
        utility::raw_u16string sequence;
        if (!console::try_encode_host_key(context_.state(), key_input_from_window(event), sequence))
        {
            return false;
        }
        if (!sequence.empty())
        {
            push_text_input(sequence);
        }
        return true;
    }

    void handle_text_input(const window_input_event &event)
    {
        scrollbar_focused_ = false;
        stop_scroll_repeat();
        if (vt_input_active() && try_encode_window_key(event))
        {
            return;
        }
        if (context_.screen().alternate_active() && (event.control || event.alt) &&
            (event.character == u'\b' || event.character == u'\x7f'))
        {
            return;
        }
        if (event.character == u'\x1b')
        {
            return;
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
        key.control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) | (event.shift ? 0x0010U : 0U) |
                                                       (event.alt ? 0x0002U : 0U));
        context_.input().push(consoleinput::input_event{key});
    }

    void handle_key_input(const window_input_event &event)
    {
        if (!event.key_down)
        {
            if (vt_input_active())
            {
                (void)try_encode_window_key(event);
            }
            return;
        }
        if (handle_scrollbar_key(event))
        {
            return;
        }
        const auto key_code = event.virtual_key;
        if (vt_input_active())
        {
            if (try_encode_window_key(event))
            {
                return;
            }
            if (event.alt && !event.control)
            {
                if (event.character >= u' ' && event.character <= u'~')
                {
                    push_text_input(utility::raw_u16string{u'\x1b', event.character});
                    return;
                }
                if (key_code >= u'A' && key_code <= u'Z')
                {
                    push_text_input(utility::raw_u16string{
                        u'\x1b', static_cast<char16_t>(event.shift ? key_code : key_code - u'A' + u'a')});
                    return;
                }
            }
            if (event.control && !event.alt && key_code >= u'A' && key_code <= u'Z')
            {
                const char16_t control_character = static_cast<char16_t>(key_code - u'A' + 1);
                push_text_input(std::u16string_view{&control_character, 1});
                return;
            }
            return;
        }
        if (!event.control && !event.alt)
        {
            scrollbar_focused_ = false;
        }
        auto key = consoleinput::key_event{
            .key = static_cast<consoleinput::virtual_key>(key_code),
            .control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) | (event.shift ? 0x0010U : 0U) |
                                                        (event.alt ? 0x0002U : 0U)),
        };
        if (event.control && key_code >= u'A' && key_code <= u'Z')
        {
            key.character = static_cast<char16_t>(key_code - u'A' + 1);
        }
        context_.input().push(consoleinput::input_event{key});
    }

    void handle_mouse_input(const window_input_event &event, dip_point mouse)
    {
        if (dragging_scrollbar_ && event.moved && event.button_down)
        {
            const auto delta = drag_last_y_ - mouse.y;
            drag_last_y_ = mouse.y;
            if (delta != 0)
            {
                scroll_by_drag_pixels(delta);
            }
            drag_motion_only_ = true;
            return;
        }
        update_scrollbar_hover(mouse);
        if (handle_scrollbar_mouse(event, mouse))
        {
            return;
        }
        if (vt_input_active() && !event.shift && !selection_.has_selection(context_) &&
            try_forward_vt_mouse(event, mouse))
        {
            return;
        }
        if (event.button == window_input_event::mouse_button::left)
        {
            if (quick_edit_active())
            {
                const auto layout = render_model_.presented_layout();
                const auto presented = render_model_.scroll_snapshot();
                selection_.on_mouse(context_, *this, layout, presented.current_row, presented.history, config_,
                                    render_model_.client_size(), window_.handle(), mouse.x, mouse.y, event.button_down,
                                    event.moved);
            }
        }
        else if (quick_edit_active() && event.wheel_delta == 0 && !event.button_down && !event.moved)
        {
            // 右键：有选区则复制并清除，否则粘贴。只在"松开且未拖动"时动作，避免拖动中被当成点击。
            if (event.button == window_input_event::mouse_button::right)
            {
                handle_right_click();
            }
            else if (event.button == window_input_event::mouse_button::middle && config_.mouse.middle_click_paste)
            {
                pending_clipboard_ = clipboard_action::paste;
            }
        }
        forward_mouse(event, mouse);
    }

    void handle_commit_input(const window_input_event &event)
    {
        composition_.clear();
        LOG2("tsf commit len=%zu", event.text.size());
        push_text_input(std::u16string_view{event.text.data(), event.text.size()});
    }

    void handle_timer_input()
    {
        handle_scroll_timer();
        const auto layout = render_model_.presented_layout();
        const auto presented = render_model_.scroll_snapshot();
        selection_.on_auto_scroll_timer(context_, *this, layout, presented.current_row, presented.history, config_,
                                        render_model_.client_size(), window_.handle());
    }

    void handle_focus_input(const window_input_event &event)
    {
        focused_ = event.focused;
        consoleinput::push_focus_input(context_.input(), context_.state(), event.focused,
                                       event.focused ? u"\x1b[I" : u"\x1b[O");
        if (!focused_)
        {
            composition_.clear();
            scrollbar_focused_ = false;
            if (dragging_scrollbar_)
            {
                end_scroll_drag();
            }
            dragging_scrollbar_ = false;
            stop_scroll_repeat();
        }
        submit_view();
    }

    [[nodiscard]] bool vt_input_active() const noexcept
    {
        return context_.state().virtual_terminal_input();
    }

    void push_text_input(std::u16string_view text)
    {
        if (text.empty())
        {
            return;
        }
        context_.input().push(consoleinput::input_event{utility::raw_u16string{text.data(), text.size()}});
    }

  private:
    [[nodiscard]] std::uint32_t pressed_mouse_buttons() const noexcept
    {
        std::uint32_t buttons = 0;
        if ((::GetKeyState(VK_LBUTTON) & 0x8000) != 0)
        {
            buttons |= 0x0001u;
        }
        if ((::GetKeyState(VK_RBUTTON) & 0x8000) != 0)
        {
            buttons |= 0x0002u;
        }
        if ((::GetKeyState(VK_MBUTTON) & 0x8000) != 0)
        {
            buttons |= 0x0004u;
        }
        return buttons;
    }

    [[nodiscard]] static console::mouse_button to_mouse_button(window_input_event::mouse_button button) noexcept
    {
        switch (button)
        {
        case window_input_event::mouse_button::left:
            return console::mouse_button::left;
        case window_input_event::mouse_button::middle:
            return console::mouse_button::middle;
        case window_input_event::mouse_button::right:
            return console::mouse_button::right;
        }
        std::unreachable();
    }

    void sync_mouse_filter_generation() noexcept
    {
        const auto generation = context_.state().mouse_tracking_generation();
        if (generation == mouse_filter_generation_)
        {
            return;
        }
        mouse_filter_generation_ = generation;
        mouse_last_cell_x_ = -1;
        mouse_last_cell_y_ = -1;
        mouse_last_was_move_ = false;
    }

    [[nodiscard]] console::mouse_input_event mouse_input_from_window(const window_input_event &event, std::int32_t x,
                                                                     std::int32_t y) const noexcept
    {
        console::mouse_input_event input;
        input.x = x;
        input.y = y;
        input.pressed_buttons = pressed_mouse_buttons();
        input.shift = event.shift;
        input.alt = event.alt;
        input.control = event.control;
        if (event.wheel_delta != 0)
        {
            if (event.wheel_horizontal)
            {
                input.action =
                    event.wheel_delta > 0 ? console::mouse_action::wheel_right : console::mouse_action::wheel_left;
            }
            else
            {
                input.action =
                    event.wheel_delta > 0 ? console::mouse_action::wheel_up : console::mouse_action::wheel_down;
            }
        }
        else if (event.moved)
        {
            input.action = console::mouse_action::move;
        }
        else
        {
            input.button = to_mouse_button(event.button);
            input.action = event.button_down ? console::mouse_action::press : console::mouse_action::release;
        }
        return input;
    }

    [[nodiscard]] bool mouse_filter_suppresses(const console::mouse_input_event &input) noexcept
    {
        const auto tracking = context_.state().tracking_mode();
        if (input.action != console::mouse_action::move || tracking == console::mouse_tracking_mode::button)
        {
            return false;
        }
        if (tracking == console::mouse_tracking_mode::none)
        {
            return false;
        }
        sync_mouse_filter_generation();
        return mouse_last_was_move_ && mouse_last_cell_x_ == input.x && mouse_last_cell_y_ == input.y;
    }

    void note_mouse_filter(const console::mouse_input_event &input) noexcept
    {
        const auto tracking = context_.state().tracking_mode();
        if (tracking != console::mouse_tracking_mode::button_event && tracking != console::mouse_tracking_mode::any)
        {
            return;
        }
        sync_mouse_filter_generation();
        mouse_last_cell_x_ = input.x;
        mouse_last_cell_y_ = input.y;
        mouse_last_was_move_ = input.action == console::mouse_action::move;
    }

    [[nodiscard]] bool try_forward_vt_mouse(const window_input_event &event, dip_point mouse)
    {
        const auto client = render_model_.client_size();
        if (client.width <= 0.0f || client.height <= 0.0f)
        {
            return false;
        }
        const auto columns = context_.screen().width();
        const auto rows = context_.screen().height();
        const auto [cell_x, cell_y] =
            window_app_calculations::cell_at_mouse(mouse, render_model_.presented_layout(), columns, rows);
        auto input =
            mouse_input_from_window(event, static_cast<std::int32_t>(cell_x), static_cast<std::int32_t>(cell_y));
        if (mouse_filter_suppresses(input))
        {
            return false;
        }
        utility::raw_u16string sequence;
        if (!console::try_encode_vt_mouse(context_.state(), context_.screen().alternate_active(), input, sequence))
        {
            return false;
        }
        note_mouse_filter(input);
        context_.input().push(consoleinput::input_event{std::move(sequence)});
        return true;
    }

    void forward_win32_mouse(const window_input_event &event, dip_point mouse)
    {
        const bool mouse_input = context_.state().mouse_input();
        if (event.wheel_delta != 0)
        {
            if (!mouse_input)
            {
                if (!event.wheel_horizontal && !context_.screen().alternate_active())
                {
                    scroll_by_wheel(event.wheel_delta);
                }
                return;
            }
        }
        else if (!mouse_input)
        {
            return;
        }

        const auto client = render_model_.client_size();
        if (client.width <= 0.0f || client.height <= 0.0f)
        {
            return;
        }
        const auto columns = context_.screen().width();
        const auto rows = context_.screen().height();
        const auto [cell_x, cell_y] =
            window_app_calculations::cell_at_mouse(mouse, render_model_.presented_layout(), columns, rows);

        consoleinput::mouse_event mouse_event;
        mouse_event.x = static_cast<std::int32_t>(cell_x);
        mouse_event.y = static_cast<std::int32_t>(cell_y);
        mouse_event.button_state = pressed_mouse_buttons();
        if (event.wheel_delta != 0)
        {
            mouse_event.button_state |= static_cast<std::uint32_t>(static_cast<std::uint16_t>(event.wheel_delta)) << 16;
            mouse_event.event_flags = event.wheel_horizontal ? 0x0008U : 0x0004U;
        }
        else if (event.moved)
        {
            mouse_event.event_flags = 0x0001U;
        }
        mouse_event.control_state =
            (event.shift ? 0x0010U : 0U) | (event.alt ? 0x0002U : 0U) | (event.control ? 0x0008U : 0U);
        context_.input().push(consoleinput::input_event{mouse_event});
    }

    void forward_mouse(const window_input_event &event, dip_point mouse)
    {
        if (!event.moved)
        {
            LOG2("mouse button=%d down=%d x=%.2f y=%.2f mode=%x tracking=%d alt=%d horizontal=%d",
                 static_cast<int>(event.button), event.button_down ? 1 : 0, static_cast<double>(mouse.x),
                 static_cast<double>(mouse.y), context_.state().input_mode, context_.state().mouse_tracking() ? 1 : 0,
                 context_.screen().alternate_active() ? 1 : 0, event.wheel_horizontal ? 1 : 0);
        }
        if (vt_input_active())
        {
            if (event.wheel_delta != 0 && !event.wheel_horizontal && !context_.screen().alternate_active())
            {
                scroll_by_wheel(event.wheel_delta);
            }
            return;
        }
        forward_win32_mouse(event, mouse);
    }

    void update_scrollbar_hover(dip_point mouse)
    {
        bool hovered = false;
        const auto client = render_model_.client_size();
        if (context_.screen().history_size() != 0 && !context_.screen().alternate_active() && client.width > 0.0f)
        {
            hovered = mouse.x >= 0.0f && mouse.y >= 0.0f && mouse.x >= client.width - 20.0f && mouse.y < client.height;
        }
        if (dragging_scrollbar_)
        {
            hovered = true;
        }
        if (hovered != scrollbar_hovered_)
        {
            scrollbar_hovered_ = hovered;
            LOG2("scrollbar hover=%d x=%.2f width=%.2f", hovered ? 1 : 0, static_cast<double>(mouse.x),
                 static_cast<double>(client.width));
            submit_view(false);
        }
    }

    void start_scroll_repeat(window_scroll_repeat_state::action action)
    {
        scroll_repeat_.start(action, window_.handle());
    }

    void stop_scroll_repeat()
    {
        scroll_repeat_.stop(window_.handle());
    }

    void handle_scroll_timer()
    {
        switch (scroll_repeat_.due_action(context_.screen().alternate_active()))
        {
        case window_scroll_repeat_state::action::line_up:
            scroll_by_rows(1.0);
            return;
        case window_scroll_repeat_state::action::line_down:
            scroll_by_rows(-1.0);
            return;
        case window_scroll_repeat_state::action::page_up:
            scroll_by_rows(static_cast<double>(std::max<std::size_t>(render_model_.grid_size().rows, 1)));
            return;
        case window_scroll_repeat_state::action::page_down:
            scroll_by_rows(-static_cast<double>(std::max<std::size_t>(render_model_.grid_size().rows, 1)));
            return;
        default:
            return;
        }
    }

    bool handle_scrollbar_mouse(const window_input_event &event, dip_point mouse)
    {
        if (context_.screen().alternate_active())
        {
            if (dragging_scrollbar_)
            {
                end_scroll_drag();
            }
            dragging_scrollbar_ = false;
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            return false;
        }
        const auto client = render_model_.client_size();
        if (client.width <= 0.0f || client.height <= 0.0f)
        {
            dragging_scrollbar_ = false;
            return false;
        }
        const auto history = context_.screen().history_size();
        if (event.button == window_input_event::mouse_button::left && !event.moved && !event.button_down)
        {
            set_scrollbar_arrow_pressed(-1);
            end_scroll_drag();
            stop_scroll_repeat();
        }
        if (history == 0)
        {
            if (dragging_scrollbar_)
            {
                end_scroll_drag();
            }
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

        const auto width = client.width;
        const auto height = client.height;
        const auto bar_width = scrollbar::default_width;
        const auto rows = std::max<std::size_t>(render_model_.grid_size().rows, 1);
        const auto scroll_row = std::min<std::size_t>(static_cast<std::size_t>(render_model_.scroll_row()), history);
        const auto top = static_cast<double>(history - scroll_row);
        const scrollbar::state state{interop::to_virtual_row_count(history + rows), interop::to_row_count(rows), top};
        const auto geometry =
            scrollbar::compute(width - bar_width, 0.0f, bar_width, height, state, scrollbar::track_inset);
        const auto hit = scrollbar::hit_test(geometry, mouse.x, mouse.y);

        if (event.button == window_input_event::mouse_button::left && !event.moved && event.button_down)
        {
            return handle_scrollbar_press(event, mouse, geometry, hit, history, rows);
        }
        if (dragging_scrollbar_)
        {
            handle_scrollbar_drag(event, mouse);
            return true;
        }
        return hit != scrollbar::hit_target::none;
    }

    bool handle_scrollbar_press(const window_input_event &event, dip_point mouse, const scrollbar::geometry &geometry,
                                scrollbar::hit_target hit, std::size_t history, std::size_t rows)
    {
        if (hit == scrollbar::hit_target::none)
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
            drag_last_y_ = mouse.y;
            stop_scroll_repeat();
            return true;
        }
        if (hit == scrollbar::hit_target::arrow_up)
        {
            set_scrollbar_arrow_pressed(0);
            scroll_by_rows(1.0);
            start_scroll_repeat(window_scroll_repeat_state::action::line_up);
            return true;
        }
        if (hit == scrollbar::hit_target::arrow_down)
        {
            set_scrollbar_arrow_pressed(1);
            scroll_by_rows(-1.0);
            start_scroll_repeat(window_scroll_repeat_state::action::line_down);
            return true;
        }
        if (event.shift)
        {
            const auto travel = std::max(1.0f, geometry.track_height - geometry.thumb_height);
            const auto fraction =
                std::clamp((mouse.y - geometry.track_y - geometry.thumb_height * 0.5f) / travel, 0.0f, 1.0f);
            const auto jump_top = static_cast<double>(fraction) * static_cast<double>(history);
            const auto jump_row = static_cast<std::size_t>(std::llround(static_cast<double>(history) - jump_top));
            set_scroll_row(interop::to_virtual_row_index(std::min(jump_row, history)));
            stop_scroll_repeat();
            return true;
        }
        if (hit == scrollbar::hit_target::above_thumb)
        {
            scroll_by_rows(static_cast<double>(rows));
            start_scroll_repeat(window_scroll_repeat_state::action::page_up);
            return true;
        }
        if (hit == scrollbar::hit_target::below_thumb)
        {
            scroll_by_rows(-static_cast<double>(rows));
            start_scroll_repeat(window_scroll_repeat_state::action::page_down);
            return true;
        }
        return true;
    }

    void handle_scrollbar_drag(const window_input_event &event, dip_point mouse)
    {
        if (!event.button_down)
        {
            dragging_scrollbar_ = false;
            update_scrollbar_hover(mouse);
            return;
        }
        if (!event.moved)
        {
            return;
        }
        const auto delta = drag_last_y_ - mouse.y;
        drag_last_y_ = mouse.y;
        if (delta != 0)
        {
            scroll_by_drag_pixels(delta);
        }
    }

    bool handle_scrollbar_key(const window_input_event &event)
    {
        if (!scrollbar_focused_ || event.control || event.alt || context_.screen().history_size() == 0 ||
            context_.screen().alternate_active())
        {
            return false;
        }
        const auto rows = static_cast<double>(std::max<std::size_t>(render_model_.grid_size().rows, 1));
        const auto key_code = event.virtual_key;
        switch (key_code)
        {
        case VK_UP:
            scroll_by_rows(1.0);
            return true;
        case VK_DOWN:
            scroll_by_rows(-1.0);
            return true;
        case VK_PRIOR:
            scroll_by_rows(rows);
            return true;
        case VK_NEXT:
            scroll_by_rows(-rows);
            return true;
        case VK_HOME:
            set_scroll_row(interop::to_virtual_row_index(context_.screen().history_size()));
            return true;
        case VK_END:
            set_scroll_row(0);
            return true;
        default:
            return false;
        }
    }

    // QuickEdit 标志启用时由本端处理选区与右键粘贴；VT 鼠标跟踪优先在
    // terminal mouse 路径处理，只有未命中或 Shift/选区退让时才走到这里。
    [[nodiscard]] bool quick_edit_active() const noexcept
    {
        return context_.state().quick_edit_mode();
    }

    void deliver_ctrl_event(DWORD event) noexcept
    {
        LOG2("deliver ctrl event=%u processes=%zu", event, processes_.size());
        session_.cancel_pending_api();
        control_.deliver(processes_, event, window_.handle());
    }

    // 锁外：真正的剪贴板写入。OpenClipboard 会被其它进程阻塞，不能在锁内。
    void commit_copy(const std::u16string &text)
    {
        (void)clipboard_.copy_text(window_.handle(), text);
    }

    // 锁外：读剪贴板。OpenClipboard 会因其它进程占用而阻塞任意长，不能在锁内。
    [[nodiscard]] std::optional<std::u16string> read_clipboard()
    {
        return clipboard_.read_text(window_.handle(), context_.screen().width() * context_.screen().height());
    }

    // 锁内：剪贴板文本不是键盘事件，按 text 一次入队；console reader 在队列
    // 边界展开成 key records，避免逐字符 push 和重复唤醒。
    void apply_clipboard_text(const std::u16string &text)
    {
        const bool vt_input = context_.state().virtual_terminal_input();
        const bool bracketed =
            vt_input && context_.state().private_mode_enabled(console::private_mode::bracketed_paste);
        selection_.clear(context_, window_.handle());
        push_text_input(clipboard_.format_paste(text, bracketed, vt_input));
    }

    // 渲染线程调用：持控制台锁把最新状态增量同步进渲染器自己的镜像。
    // 这是唯一的跨线程读取点；锁内只做行复制，不做字形解析或 GPU 工作。
    // UIA 的滚动动作落到 UI-owned scroll model。
    static void uia_document_metrics(void *context, uia_document_metrics &result)
    {
        auto *self = static_cast<real_window_app *>(context);
        std::unique_lock<win32::srwlock> console_lock{self->shared_.lock()};
        const auto &screen = self->context_.screen();
        result.history = screen.history_size();
        result.visible_rows = static_cast<std::size_t>(screen.height());
        result.width = static_cast<std::size_t>(screen.width());
    }

    static void uia_document_snapshot(void *context, uia_text_snapshot &result)
    {
        auto *self = static_cast<real_window_app *>(context);
        char16_t sample{};
        {
            std::unique_lock<win32::srwlock> console_lock{self->shared_.lock()};
            const auto &screen = self->context_.screen();
            const auto &state = self->context_.state();
            const auto history = screen.history_size();
            const auto visible_rows = static_cast<std::size_t>(screen.height());
            const auto width = static_cast<std::size_t>(screen.width());
            const auto rows = history + visible_rows;

            result.text.clear();
            result.row_offsets.clear();
            result.row_lengths.clear();
            result.row_offsets.reserve(rows);
            result.row_lengths.reserve(rows);
            result.history = history;
            result.visible_rows = visible_rows;
            result.width = width;

            if (const auto *selection = self->selection_.renderer_override(); selection != nullptr)
            {
                result.selection = *selection;
            }
            else if (const auto &selection = state.selection(); selection.active)
            {
                result.selection = selection;
                result.selection.anchor_y = interop::to_virtual_row_index(selection.anchor_y + history);
                result.selection.caret_y = interop::to_virtual_row_index(selection.caret_y + history);
            }
            result.cursor = screen.cursor_position();

            std::u16string line;
            for (std::size_t y = 0; y < rows; ++y)
            {
                result.row_offsets.push_back(result.text.size());
                screen.virtual_line_text_into(y, line);
                while (!line.empty() && line.back() == u' ')
                {
                    line.pop_back();
                }
                result.row_lengths.push_back(line.size());
                result.text.append(line);
                if (y + 1 < rows)
                {
                    result.text.append(u"\r\n");
                }
            }

            sample = visible_rows > 0 && width > 0 ? screen.at(0, 0).primary() : char16_t{};
        }

        LOG2("uia snapshot history=%zu height=%zu width=%zu text=%zu sample=%04x", result.history, result.visible_rows,
             result.width, result.text.size(), static_cast<unsigned>(sample));
        while (result.row_offsets.size() > 1 && result.row_lengths.back() == 0)
        {
            result.row_offsets.pop_back();
            result.row_lengths.pop_back();
            if (result.text.size() >= 2)
            {
                result.text.resize(result.text.size() - 2);
            }
        }
    }

    // UIA 的滚动动作落到 UI-owned scroll model（正数 = 向历史滚动）。
    static void uia_scroll_rows(void *context, double rows)
    {
        static_cast<real_window_app *>(context)->scroll_by_rows(rows);
    }

    // UIA 的选区坐标是“历史 + 可见行”的虚拟行号，统一交给 window_selection 保存。
    static void uia_select(void *context, std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x,
                           std::size_t caret_y)
    {
        auto *self = static_cast<real_window_app *>(context);
        self->select_cells(anchor_x, anchor_y, caret_x, caret_y);
    }

    static void uia_presented_layout(void *context, cell_grid_layout &layout)
    {
        auto *self = static_cast<real_window_app *>(context);
        layout = self->render_model_.presented_layout();
    }

    static void uia_presented_scroll(void *context, interop::virtual_row_index &row,
                                     interop::history_row_count &history)
    {
        auto *self = static_cast<real_window_app *>(context);
        const auto snapshot = self->render_model_.scroll_snapshot();
        row = snapshot.current_row;
        history = snapshot.history;
    }

    bool sync_renderer_view(renderer_view &view, renderer_composition_state &composition)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        composition.update_on_input(composition_.text(), composition_.generation());
        auto &screen = context_.screen();
        auto &state = context_.state();
        LOG2("provider screen=%zux%zu cursor=(%d,%d)", screen.width(), screen.height(), screen.cursor_x(),
             screen.cursor_y());

        renderer_sync_input input{screen, state};
        input.focused = focused_;
        input.client_size = client_size_.extent();
        input.dpi = render_model_.dpi();
        input.selection_override = selection_.renderer_override();

        const bool changed = view.sync_from(input);
        view.set_scrollbar_hovered(scrollbar_hovered_);
        if (changed)
        {
            LOG2("renderer sync changed epoch=%llu history=%zu",
                 static_cast<unsigned long long>(shared_.damage_epoch()), screen.history_size());
        }
        return changed;
    }

    // 由渲染线程调用；sync_renderer_view 在 console 锁内读取 composition 和 console 状态。
  public:
    bool provide(renderer_view &view, renderer_composition_state &composition)
    {
        return sync_renderer_view(view, composition);
    }

    // Renderer thread publishes geometry only when it changes. The provider
    // takes the console lock, so no atomic transport is needed.
    void provide_terminal_metrics(const console::terminal_metrics &metrics)
    {
        std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
        context_.state().set_terminal_metrics(metrics);
    }

    [[nodiscard]] window_scroll_snapshot provide_scroll_snapshot() noexcept
    {
        return render_model_.renderer_scroll_snapshot();
    }

    [[nodiscard]] bool provide_dark() const noexcept
    {
        return render_model_.dark();
    }

    [[nodiscard]] bool provide_transparent() const noexcept
    {
        return render_model_.transparent();
    }

  private:
    // 调用方持有 console 锁。滚动模型自己持锁，renderer 只读其快照。
    void sync_scroll_content(bool resized) noexcept
    {
        render_model_.update_scroll_content(context_.screen().history_size(), context_.screen().alternate_active(),
                                            context_.screen().height(), resized);
    }

    void set_client_size(std::uint32_t width, std::uint32_t height, UINT dpi) noexcept
    {
        assert(width <= std::numeric_limits<interop::window_dimension>::max());
        assert(height <= std::numeric_limits<interop::window_dimension>::max());
        assert(dpi != 0);
        client_size_.set(interop::window_extent{static_cast<interop::window_dimension>(width),
                                                static_cast<interop::window_dimension>(height)});
        render_model_.update_viewport(interop::window_extent{static_cast<interop::window_dimension>(width),
                                                             static_cast<interop::window_dimension>(height)},
                                      dpi);
    }
    void submit_view(bool notify_text_change = true)
    {
        sync_scroll_content(false);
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
        if (context_.state().output.take_cwd_changed())
        {
            LOG2("cwd notification applied length=%zu", context_.state().cwd.size());
        }

        const bool alternate = context_.screen().alternate_active();
        if (alternate != alternate_active_)
        {
            alternate_active_ = alternate;
            scrollbar_hovered_ = false;
            scrollbar_focused_ = false;
            if (dragging_scrollbar_)
            {
                end_scroll_drag();
            }
            dragging_scrollbar_ = false;
            stop_scroll_repeat();
            selection_.on_alternate_screen_changed(window_.handle());
        }

        if (config_.accessibility.uia_enable && notify_text_change)
        {
            // UIA 直接从唯一 console 状态构建文本快照，不再保留整屏副本；
            // 这里只负责按 epoch 变化通知无障碍客户端"文本变了"。
            window_.notify_text_changed(shared_.damage_epoch());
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
        window_.shutdown_uia();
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
    win32::event renderer_failure_event_{win32::create_tag, true, false};
    std::atomic_bool renderer_failed_{};
    coreio::condrv_objects objects_;
    coreio::window_endpoint window_endpoint_;
    corehost::console::console_shared_state shared_;
    corehost::console::console_context context_;
    // API 服务由 app 装配（C1 第 2 步）。
    consoleapi::host_console_api api_;
    conpty::host_console_session<Transport, coreio::server_connection, real_window_app> session_;
    win32::handle_view server_handle_;
    Control control_;
    Initializer initializer_;
    config::corehost_config config_;
    window_render_model render_model_;
    real_window_source<real_window_app> window_;
    std::u16string title_;
    window_clipboard clipboard_;
    window_selection selection_;
    std::uint64_t bell_count_{};
    interop::dip drag_last_y_{};
    bool drag_motion_only_{};
    bool focused_{true};
    bool alternate_active_{};
    bool grid_ready_{};
    bool scrollbar_hovered_{};
    bool scrollbar_focused_{};
    bool dragging_scrollbar_{};
    std::uint32_t mouse_filter_generation_{};
    std::int32_t mouse_last_cell_x_{-1};
    std::int32_t mouse_last_cell_y_{-1};
    bool mouse_last_was_move_{};
    clipboard_action pending_clipboard_{clipboard_action::none};
    std::u16string pending_copy_text_{};
    window_scroll_repeat_state scroll_repeat_;
    window_client_size_state client_size_;
    renderer_view_worker<real_window_app> renderer_;
    window_composition_input_state composition_;
    std::atomic_bool client_exited_{};
    bool server_stopped_{};
    // 退出信息已写入标题：之后不再跟随控制台标题变化。
    bool exit_notice_printed_{};
};

} // namespace corehost::window
