#pragma once

#include "condrv_io.hpp"
#include "condrv_server_source.hpp"
#include "console_ctrl.hpp"
#include "process_registry.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "input_payload.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "real_window_source.hpp"
#include "renderer_view_worker.hpp"
#include "scrollbar.hpp"
#include "window_clipboard.hpp"
#include "uia_provider.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/com_apartment.hpp"

#include <Windows.h>
#include <atomic>
#include <cmath>
#include <dwmapi.h>

#include <algorithm>
#include <cstddef>
#include <shared_mutex>
#include <string>
#include <utility>

namespace corehost::window
{

// Real-window composition: real HWND input, ConDrv server, console kernel and
// renderer_view worker. Clipboard/UIA/TSF composition are separate modules.
template <typename Transport>
class real_window_app
{
  public:
    real_window_app(Transport &transport, win32::handle_view server, coreio::io_msg *initial_connect, short width,
                    short height, const config::corehost_config &config, window_launch_options launch,
                    win32::u16cstring_view initial_title, win32::handle_view input_event)
        : transport_{transport}, payload_{server},
          kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height), payload_, input_event,
                  input_space_.view()},
          kernel_ingress_{kernel_, config.console.text_measurement, config.console.ambiguous_is_wide},
          connection_{server, kernel_}, raw_{kernel_}, server_ingress_{connection_, kernel_ingress_, raw_, server},
          server_{transport_}, pump_{server_ingress_}, server_handle_{server},
          window_{initial_window_size(width, height), config.ime.tsf_enabled, launch, initial_title, *this},
          config_{config}, clipboard_{config_}, renderer_{config_, *this, kernel_.damage_event()}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        server_.set_handler(*this);
        // 初始标题（通常来自 shell::get_shell().name）也要成为控制台标题：
        // 否则 GetConsoleTitle 返回空串，edit 之类"取标题→改→还原"的程序
        // 保存下来的是空串，退出时无法把窗口标题还原回去。
        kernel_.state().title.assign(initial_title.data(), initial_title.size());
        kernel_.state().original_title.assign(initial_title.data(), initial_title.size());
        LOG2("app console config::text_measurement=%d ambiguous_is_wide=%d",
             static_cast<int>(config.console.text_measurement), config.console.ambiguous_is_wide ? 1 : 0);
        if (initial_connect != nullptr && connection_.handle(*initial_connect))
        {
            coreio::complete_io(server_handle_, initial_connect->complete);
        }
    }

    real_window_app(const real_window_app &) = delete;
    real_window_app &operator=(const real_window_app &) = delete;

    ~real_window_app()
    {
        LOG2("app wait stop");
        stop_components();
        LOG2("app stopped");
    }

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
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            closed = handle_input(event);
            action = pending_clipboard_;
            pending_clipboard_ = clipboard_action::none;
            (void)pump_.complete_pending();
            kernel_.bump_damage();
            submit_view();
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
            return;
        case clipboard_action::copy: {
            std::optional<std::u16string> text;
            {
                std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
                text = selection_text();
            }
            if (text)
            {
                (void)commit_copy(std::move(*text));
            }
            return;
        }
        case clipboard_action::paste: {
            const auto text = read_clipboard();
            if (!text)
            {
                return;
            }
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
            apply_clipboard_text(*text);
            (void)pump_.complete_pending();
            kernel_.bump_damage();
            submit_view();
            return;
        }
        }
    }
    // 只有 UIA 的 select 回调会走到这里，而它在 UI 线程上执行；console_state 归控制台
    // 线程独占，因此必须持控制台锁写入，否则与 handle_input 的写入构成竞态。
    void select_cells(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
        kernel_.state().set_selection(anchor_x, anchor_y, caret_x, caret_y, kernel_.screen().width(),
                                      kernel_.screen().height());
    }

    void request_stop() noexcept
    {
        (void)::SetEvent(quit_.get());
        transport_.stop();
    }

    // Outer window size for the requested client area, scaled to the system DPI.
    // Called once from the initializer list, so window_ needs no extra members.
    [[nodiscard]] static SIZE initial_window_size(short columns, short rows) noexcept
    {
        const auto dpi = ::GetDpiForSystem();
        RECT frame{0, 0, static_cast<LONG>(static_cast<std::int64_t>(columns) * 8 * dpi / 96),
                   static_cast<LONG>(static_cast<std::int64_t>(rows) * 16 * dpi / 96)};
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
        (void)::AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(style), FALSE, static_cast<DWORD>(ex_style),
                                         ::GetDpiForWindow(window_.handle()));
        window_.set_minimum_track_size(frame.right - frame.left, frame.bottom - frame.top);
    }

    void start()
    {

        LOG2("app start window");
        window_.start();
        LOG2("app window created");
        if (config_.accessibility.uia_enable)
        {
            window_.set_uia_factory(*this);
        }

        renderer_.set_transparent_background(apply_window_appearance());
        window_.show();
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        // UI 线程持控制台锁把窗口输入直写进控制台，不再经过 mailbox。
        {
            std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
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
            kernel_.resize(static_cast<std::uint16_t>(initial_grid.columns),
                           static_cast<std::uint16_t>(initial_grid.rows));
            update_minimum_window_size();
        }
        LOG2("app server start");
        server_.start();
    }

    // 输入队列的容量判断也在中断通道内，与写入方保持同一把锁。
    [[nodiscard]] bool input_full() noexcept
    {
        std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
        return kernel_.input().full();
    }

    void wait()
    {
        const HANDLE waits[] = {
            quit_.get(),
            server_.stopped_event().get(),
            renderer_.grid_event().get(),
        };
        for (;;)
        {
            if (input_full())
            {
                ::ResetEvent(input_space_.get());
                const HANDLE full_waits[] = {
                    quit_.get(),
                    server_.stopped_event().get(),
                    input_space_.get(),
                };
                const auto full_wait = ::WaitForMultipleObjects(3, full_waits, FALSE, INFINITE);
                if (full_wait == WAIT_OBJECT_0 || full_wait == WAIT_OBJECT_0 + 1)
                {
                    break;
                }
                if (full_wait != WAIT_OBJECT_0 + 2)
                {
                    win32::throw_last_error();
                }
                continue;
            }

            const auto wait = ::WaitForMultipleObjects(3, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 1)
            {
                break;
            }
            if (wait == WAIT_OBJECT_0 + 2)
            {
                const auto grid = renderer_.grid_size();
                std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
                LOG2("app grid event columns=%zu rows=%zu screen=%zux%zu", grid.columns, grid.rows,
                     kernel_.screen().width(), kernel_.screen().height());
                const auto columns = grid.columns;
                const auto rows = grid.rows;
                if (columns > 1 && rows > 1 &&
                    (kernel_.screen().width() != columns || kernel_.screen().height() != rows))
                {
                    kernel_.resize(static_cast<std::uint16_t>(columns), static_cast<std::uint16_t>(rows));
                    consoleinput::window_event resized{};
                    resized.width = static_cast<std::int16_t>(columns);
                    resized.height = static_cast<std::int16_t>(rows);
                    kernel_.input().push(consoleinput::input_event{resized});
                    (void)pump_.complete_pending();
                    kernel_.bump_damage();
                    submit_view();
                }
                continue;
            }
            win32::throw_last_error();
        }

        // 窗口关闭时先通知客户端
        // 控制台要没了，再拆组件。少了这一步，客户端仍在读输入而宿主已经开始
        // 销毁控制台，PowerShell 的 PSReadLine 后台线程会在 System.Console.ReadKey
        // 里抛未捕获的 InvalidOperationException（WER fault bucket
        // 1326533859606945315，与 ConPTY 模式同一个桶）。
        LOG2("app delivering CTRL_CLOSE before stop");
        deliver_ctrl_event(CTRL_CLOSE_EVENT);

        LOG2("app wait stop");
        stop_components();
        LOG2("app stopped");
    }

    void run()
    {
        win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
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
        std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
        pump_.handle(message, completion);
        if (!kernel_.input().empty())
        {
            (void)pump_.complete_pending();
        }
        kernel_.bump_damage();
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

    bool apply_window_appearance() noexcept
    {
        const auto hwnd = window_.handle();
        BOOL dark = theme_is_dark(config_.color.mode, true) ? TRUE : FALSE;
        (void)::DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        bool backdrop_applied = false;
        if (config_.window_behavior.backdrop != config::backdrop_mode::none)
        {
            const int backdrop = config_.window_behavior.backdrop == config::backdrop_mode::mica ? 2 : 3;
            const auto result = ::DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
            backdrop_applied = SUCCEEDED(result);
            LOG2("window backdrop mode=%d hr=%08x", backdrop, static_cast<unsigned>(result));
        }
        if (!config_.window_behavior.shadow)
        {
            const int policy = 1;                                            // DWMNCRP_DISABLED
            (void)::DwmSetWindowAttribute(hwnd, 2, &policy, sizeof(policy)); // DWMWA_NCRENDERING_POLICY
        }
        if (config_.window_behavior.opacity < 255)
        {
            const auto style = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            (void)::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED);
            (void)::SetLayeredWindowAttributes(hwnd, 0, config_.window_behavior.opacity, LWA_ALPHA);
        }
        return backdrop_applied;
    }

    bool handle_input(const window_input_event &event)
    {
        LOG2("app input type=%u char=%04x", static_cast<unsigned>(event.type), static_cast<unsigned>(event.character));
        consoleinput::key_event key{};
        switch (event.type)
        {
        case window_input_event::kind::text: {
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            if (kernel_.screen().alternate_active() && (event.control || event.alt) &&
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
            kernel_.input().push(consoleinput::input_event{key});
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
                    kernel_.input().push(consoleinput::input_event{consoleinput::key_event{
                        .character = u'\x1b',
                        .key = static_cast<consoleinput::virtual_key>(VK_ESCAPE),
                        .key_down = true,
                    }});
                    kernel_.input().push(consoleinput::input_event{consoleinput::key_event{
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
            if (!kernel_.screen().alternate_active() && event.control && (key_code == u'C' || key_code == u'c'))
            {
                const auto &selection = kernel_.state().selection();
                if (selection.active)
                {
                    pending_clipboard_ = clipboard_action::copy;
                }
                else
                {
                    deliver_ctrl_event(CTRL_C_EVENT);
                }
                return false;
            }
            if (!kernel_.screen().alternate_active() && event.control && (key_code == u'V' || key_code == u'v'))
            {
                pending_clipboard_ = clipboard_action::paste;
                return false;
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
            kernel_.input().push(consoleinput::input_event{key});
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
                    if (kernel_.state().selection().active)
                    {
                        pending_clipboard_ = clipboard_action::copy;
                        kernel_.state().clear_selection();
                    }
                    else
                    {
                        pending_clipboard_ = clipboard_action::paste;
                    }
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
        case window_input_event::kind::resize:
            if (event.width > 0 && event.height > 0)
            {
                set_client_size(static_cast<std::uint32_t>(event.width), static_cast<std::uint32_t>(event.height));
            }
            renderer_.request_redraw();
            return false;
        case window_input_event::kind::timer:
            (void)handle_scroll_timer();
            return false;
        case window_input_event::kind::close:
            // 用户关闭窗口：控制台线程的主循环等的是 quit_，这里直接置位，
            // 不必把 closed 一路传回去再处理。
            LOG2("app window closed; stopping console loop");
            (void)::SetEvent(quit_.get());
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
        return (kernel_.state().input_mode & 0x0200) != 0;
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
        kernel_.input().push(std::move(event));
    }

  private:
    // VT key-sequence helpers shared by vt_key_sequence. Static members instead of
    // closures so the key switch carries no captured state.
    static void append_decimal(utility::raw_u16string &text, int value)
    {
        for (const auto ch : std::to_string(value))
        {
            text.push_back(static_cast<char16_t>(ch));
        }
    }

    [[nodiscard]] static utility::raw_u16string vt_key_with_parameters(int code, char16_t final, bool tilde,
                                                                       int modifiers)
    {
        utility::raw_u16string text;
        text.push_back(u'\x1b');
        text.push_back(u'[');
        append_decimal(text, code);
        if (modifiers != 1)
        {
            text.push_back(u';');
            append_decimal(text, modifiers);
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
        return (kernel_.state().input_mode & 0x0200) != 0 && kernel_.state().mouse_tracking() &&
               kernel_.state().private_modes.test(1006);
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
        for (const auto ch : std::to_string(code))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(u';');
        for (const auto ch : std::to_string(x + 1))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(u';');
        for (const auto ch : std::to_string(y + 1))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(release ? u'm' : u'M');
        kernel_.input().push(consoleinput::input_event{std::move(sequence)});
    }

    void forward_mouse(const window_input_event &event)
    {
        if (!event.moved)
        {
            LOG2("mouse button=%d down=%d x=%d y=%d mode=%x tracking=%d alt=%d", static_cast<int>(event.button),
                 event.button_down ? 1 : 0, event.mouse_x, event.mouse_y, kernel_.state().input_mode,
                 kernel_.state().mouse_tracking() ? 1 : 0, kernel_.screen().alternate_active() ? 1 : 0);
        }
        if (event.wheel_delta != 0)
        {
            if (kernel_.screen().alternate_active() && vt_mouse_active())
            {
                RECT client{};
                if (::GetClientRect(window_.handle(), &client) == TRUE && client.right > 0 && client.bottom > 0)
                {
                    const auto columns = kernel_.screen().width();
                    const auto rows = kernel_.screen().height();
                    const auto [cell_x, cell_y] = cell_at_mouse(event, columns, rows);
                    push_vt_mouse(static_cast<int>(cell_x), static_cast<int>(cell_y), 0, false, true,
                                  event.wheel_delta);
                    return;
                }
            }
            LOG2("wheel delta=%d alternate=%d", event.wheel_delta, kernel_.screen().alternate_active() ? 1 : 0);
            if (!kernel_.screen().alternate_active())
            {
                renderer_.scroll_by_wheel(event.wheel_delta);
                return;
            }
            kernel_.input().push(consoleinput::input_event{consoleinput::mouse_event{
                .x = 0,
                .y = 0,
                .button_state = static_cast<std::uint32_t>(static_cast<std::uint16_t>(event.wheel_delta)) << 16,
                .event_flags = 0x0004U,
            }});
            return;
        }
        if ((kernel_.state().input_mode & 0x0010) == 0 && !kernel_.state().mouse_tracking())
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

        const auto columns = kernel_.screen().width();
        const auto rows = kernel_.screen().height();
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

        kernel_.input().push(consoleinput::input_event{consoleinput::mouse_event{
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
        if (kernel_.screen().history_size() != 0 && !kernel_.screen().alternate_active() && width > 0)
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
            submit_view();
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
        if (repeat_action_ == scroll_repeat_action::none || kernel_.screen().alternate_active() ||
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
        if (kernel_.screen().alternate_active())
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
        const auto history = kernel_.screen().history_size();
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

        const auto scale = static_cast<float>(::GetDpiForWindow(window_.handle())) / 96.0f;
        const auto width = static_cast<float>(client.right - client.left);
        const auto height = static_cast<float>(client.bottom);
        const auto bar_width = scrollbar::default_width * scale;
        const auto rows = std::max<std::size_t>(renderer_.grid_rows(), 1);
        const auto scroll_row = std::min(renderer_.scroll_row(), history);
        const auto top = static_cast<double>(history - scroll_row);
        const scrollbar::state state{history + rows, rows, top};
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
                renderer_.set_scroll_row(std::min(jump_row, history));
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
        if (!scrollbar_focused_ || event.control || event.alt || kernel_.screen().history_size() == 0 ||
            kernel_.screen().alternate_active())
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
            renderer_.set_scroll_row(kernel_.screen().history_size());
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
               ((kernel_.state().input_mode & 0x0040) != 0 || (kernel_.state().input_mode & 0x0010) == 0);
    }

    [[nodiscard]] std::pair<std::size_t, std::size_t> cell_at_mouse(const window_input_event &event,
                                                                    std::size_t columns, std::size_t rows)
    {
        const auto layout = renderer_.presented_layout();
        const auto cell = layout.cell_at(static_cast<float>(std::max<int>(0, event.mouse_x)),
                                         static_cast<float>(std::max<int>(0, event.mouse_y)));
        return {std::min(columns - 1, cell.x), std::min(rows - 1, cell.y)};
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

        const auto columns = kernel_.screen().width();
        const auto rows = kernel_.screen().height();
        const auto [cell_x, cell_y] = cell_at_mouse(event, columns, rows);
        const auto presented = renderer_.presented_scroll();
        const auto scroll_row = std::min(presented.row, presented.history);
        const auto view_top = presented.history - scroll_row;
        const auto virtual_y = std::min(presented.history + rows - 1, view_top + cell_y);

        if (event.button_down && !event.moved && !selecting_)
        {
            const auto now = ::GetTickCount64();
            const bool same = cell_x == last_click_x_ && cell_y == last_click_y_ &&
                              now - last_click_time_ <= static_cast<std::uint64_t>(::GetDoubleClickTime());
            click_count_ = same ? click_count_ + 1 : 1;
            last_click_time_ = now;
            last_click_x_ = cell_x;
            last_click_y_ = cell_y;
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
                                      .anchor_y = virtual_y,
                                      .caret_x = columns - 1,
                                      .caret_y = virtual_y};
                sync_selection_to_kernel();
                click_count_ = 0;
                return;
            }
            virtual_selection_ = {.active = false,
                                  .mode = corehost::console::selection_mode::text,
                                  .anchor_x = cell_x,
                                  .anchor_y = virtual_y,
                                  .caret_x = cell_x,
                                  .caret_y = virtual_y};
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
            const auto layout = renderer_.presented_layout();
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
                virtual_selection_.caret_x = cell_x;
                virtual_selection_.caret_y = virtual_y;
            }
            sync_selection_to_kernel();
        }
    }

    void sync_selection_to_kernel()
    {
        const auto history = kernel_.screen().history_size();
        if (virtual_selection_.active && virtual_selection_.anchor_y >= history &&
            virtual_selection_.caret_y >= history)
        {
            kernel_.state().set_selection(virtual_selection_.anchor_x, virtual_selection_.anchor_y - history,
                                          virtual_selection_.caret_x, virtual_selection_.caret_y - history,
                                          kernel_.screen().width(), kernel_.screen().height(), virtual_selection_.mode);
        }
        else
        {
            kernel_.state().clear_selection();
        }
    }

    void deliver_ctrl_event(DWORD event) noexcept
    {
        (void)pump_.cancel_pending_api();
        coreio::ctrl_delivery delivery;
        delivery.deliver_to_all(kernel_.processes(), event, window_.handle());
    }

    // A cell is part of a word when it exists and is not blank. Member helpers so
    // select_word carries no captured state.
    [[nodiscard]] bool is_word_at(std::size_t column, std::size_t virtual_y, std::size_t history) const noexcept
    {
        if (virtual_y < history)
        {
            const auto line = kernel_.screen().history_line(virtual_y);
            const auto cell = column < line.size() ? line[column] : screen::cell::blank(screen::default_cell_style);
            return !cell.is_blank() && cell.primary() != u' ';
        }
        const auto cell = kernel_.screen().at(column, virtual_y - history);
        return !cell.is_blank() && cell.primary() != u' ';
    }

    void select_word(std::size_t x, std::size_t virtual_y)
    {
        const auto columns = kernel_.screen().width();
        const auto history = kernel_.screen().history_size();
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
                              .anchor_x = begin,
                              .anchor_y = virtual_y,
                              .caret_x = end,
                              .caret_y = virtual_y};
        sync_selection_to_kernel();
    }

    // 锁内：把选区文本取出来（纯内存）。写剪贴板在锁外做，见 commit_clipboard。
    [[nodiscard]] std::optional<std::u16string> selection_text()
    {
        if (!kernel_.state().selection().active)
        {
            return std::nullopt;
        }
        std::u16string text;
        kernel_.state().selected_text_into(kernel_.screen(), text);
        if (text.empty())
        {
            return std::nullopt;
        }
        return text;
    }

    // 锁外：真正的剪贴板写入。OpenClipboard 会被其它进程阻塞，不能在锁内。
    bool commit_copy(std::u16string &&text)
    {
        return clipboard_.copy_text(window_.handle(), text);
    }

    // 锁外：读剪贴板。OpenClipboard 会因其它进程占用而阻塞任意长，不能在锁内。
    [[nodiscard]] std::optional<std::u16string> read_clipboard()
    {
        return clipboard_.read_text(window_.handle(), kernel_.screen().width() * kernel_.screen().height(), false);
    }

    // 锁内：把剪贴板文本展开成按键事件喂进输入队列（纯内存）。
    void apply_clipboard_text(const std::u16string &text)
    {
        kernel_.state().clear_selection();
        for (const auto character : text)
        {
            kernel_.input().push(consoleinput::input_event{consoleinput::key_from_text_character(character)});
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
        const auto history = self->kernel_.screen().history_size();
        self->select_cells(anchor_x, anchor_y > history ? anchor_y - history : 0, caret_x,
                           caret_y > history ? caret_y - history : 0);
    }

    bool sync_renderer_view(renderer_view &view)
    {
        std::unique_lock<win32::srwlock> console_lock{kernel_.lock()};
        auto &screen = kernel_.screen();
        auto &state = kernel_.state();

        const bool scrolled = screen.take_scroll_up() != 0;
        const bool alternate_changed = state.alternate_changed;
        state.alternate_changed = false;
        const bool viewport_changed = state.take_viewport_changed();
        (void)state.take_cursor_changed();
        (void)state.take_cursor_attributes_changed();
        const bool scrollback_cleared = state.take_scrollback_cleared();

        renderer_sync_input input;
        input.screen = &screen;
        input.state = &state;
        input.force_full = scrolled || alternate_changed || viewport_changed;
        input.scrollback_cleared = scrollback_cleared;
        input.composition = std::u16string_view{composition_.data(), composition_.size()};
        input.focused = focused_;
        const auto client_size = client_size_.load(std::memory_order_relaxed);
        input.client_width = static_cast<std::uint32_t>(client_size >> 32);
        input.client_height = static_cast<std::uint32_t>(client_size & 0xFFFFFFFFu);
        input.selection_override = virtual_selection_.active ? &virtual_selection_ : nullptr;

        const bool changed = view.sync_from(input);
        view.set_scrollbar_hovered(scrollbar_hovered_);
        screen.clear_damage();
        if (changed)
        {
            LOG2("renderer sync changed epoch=%llu full=%d scroll=%d alt=%d viewport=%d cleared=%d",
                 static_cast<unsigned long long>(kernel_.damage_epoch()), input.force_full ? 1 : 0, scrolled ? 1 : 0,
                 alternate_changed ? 1 : 0, viewport_changed ? 1 : 0, scrollback_cleared ? 1 : 0);
        }
        return changed;
    }

    // 前提：调用方已持有 kernel_.lock()（SRWLock 不可递归，这里不再加锁）。
  public:
    bool provide(renderer_view &view)
    {
        return sync_renderer_view(view);
    }

  private:
    void set_client_size(std::uint32_t width, std::uint32_t height) noexcept
    {
        client_size_.store((static_cast<std::uint64_t>(width) << 32) | height, std::memory_order_relaxed);
        renderer_.request_redraw();
    }
    void submit_view()
    {
        const auto bell_count = kernel_.state().bell_count;
        if (bell_count != bell_count_)
        {
            bell_count_ = bell_count;
            window_.notify_bell(config_.bell.mode);
        }

        if (!config_.title.force_corehost)
        {
            auto &state = kernel_.state();
            if (state.take_title_changed())
            {
                window_.set_title(state.title);
            }
        }

        const bool alternate = kernel_.screen().alternate_active();
        if (alternate != alternate_active_)
        {
            alternate_active_ = alternate;
            renderer_.set_scroll_row(0);
            scrollbar_hovered_ = false;
            scrollbar_focused_ = false;
            dragging_scrollbar_ = false;
            stop_scroll_repeat();
        }

        if (config_.accessibility.uia_enable)
        {
            // UIA 直接读渲染器镜像（见 iomodel.md 阶段 4），不再保留整屏副本；
            // 这里只负责按 epoch 变化通知无障碍客户端"文本变了"。
            const auto epoch = kernel_.damage_epoch();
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
        if (::GetClientRect(window_.handle(), &client) == TRUE && kernel_.screen().width() > 0 &&
            kernel_.screen().height() > 0)
        {
            const auto cell_width = (client.right - client.left) / static_cast<LONG>(kernel_.screen().width());
            const auto cell_height = (client.bottom - client.top) / static_cast<LONG>(kernel_.screen().height());
            const auto cursor = kernel_.screen().cursor_position();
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

    void stop_components() noexcept
    {
        if (stopped_)
        {
            return;
        }
        stopped_ = true;
        transport_.stop();
        if (uia_provider_)
        {
            (void)::UiaDisconnectProvider(uia_provider_.get());
            ::UiaDisconnectAllProviders();
            window_.set_uia_root(nullptr);
            uia_provider_ = nullptr;
            uia_events_ = nullptr;
        }
        server_.stop_and_join();

        renderer_.stop();

        window_.stop_tsf();
        window_.stop_and_join();
    }

    Transport &transport_;
    // 必须先于 kernel_ 声明：console_api 持有它的引用，且它的析构要晚于 kernel_。
    coreio::input_payload_reader payload_;
    win32::event input_space_{win32::create_tag, true, false};
    corehost::console::console_kernel kernel_;
    corehost::console::console_kernel_ingress kernel_ingress_;
    corehost::conpty::console_connection_ingress<> connection_;
    corehost::conpty::console_raw_ingress raw_;
    corehost::conpty::console_server_ingress<> server_ingress_;
    coreio::condrv_server_source<Transport, real_window_app> server_;
    corehost::conpty::console_server_frame_pump<> pump_;
    win32::handle_view server_handle_;
    real_window_source<real_window_app> window_;
    config::corehost_config config_;
    winrt::com_ptr<IRawElementProviderSimple> uia_provider_;
    winrt::com_ptr<IUiaEvents> uia_events_;
    window_clipboard clipboard_;
    std::size_t last_click_x_{};
    std::size_t last_click_y_{};
    std::uint64_t last_click_time_{};
    std::uint64_t bell_count_{};
    std::atomic<std::uint64_t> client_size_{};
    int click_count_{};
    corehost::console::selection_range virtual_selection_{};
    bool selecting_{};
    std::int16_t selection_anchor_pixel_x_{};
    bool focused_{true};
    bool alternate_active_{};
    bool scrollbar_hovered_{};
    bool scrollbar_focused_{};
    bool dragging_scrollbar_{};
    clipboard_action pending_clipboard_{clipboard_action::none};
    int drag_last_y_{};
    scroll_repeat_action repeat_action_{scroll_repeat_action::none};
    UINT_PTR repeat_timer_{};
    ULONGLONG repeat_started_{};
    renderer_view_worker<real_window_app> renderer_;
    utility::raw_u16buffer composition_;
    win32::event quit_{win32::create_tag, true, false};
    bool stopped_{};
    bool uia_text_initialized_{};
    std::uint64_t uia_epoch_{};
};

} // namespace corehost::window
