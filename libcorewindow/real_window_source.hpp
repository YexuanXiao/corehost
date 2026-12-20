#pragma once

#include "libconfig/config.hpp"
#include "libinterop/window_geometry.hpp"
#include "window_tsf_input.hpp"
#include "window_placement_state.hpp"
#include "window_theme_listener.hpp"
#include "window_key_info_table.hpp"
#include "window_uia_root_state.hpp"
#include "window_client_size_state.hpp"
#include "utility/abi_string.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/com_apartment.hpp"
#include "win32/srwlock.hpp"
#include "win32/thread.hpp"

#include <Windows.h>
#include <winrt/base.h>
#include "winrt/WindowsUdk.UI.Themes.h"
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include "utility/raw_buffer.hpp"

inline constexpr UINT wm_app_theme_changed = WM_APP + 0x314;
inline constexpr UINT wm_app_window_visibility = WM_APP + 0x315;
inline constexpr UINT wm_app_enable_uia = WM_APP + 0x316;
inline constexpr UINT wm_app_shutdown_uia = WM_APP + 0x317;

namespace corehost::window
{

struct window_input_event
{
    enum class kind : std::uint8_t
    {
        text,
        key,
        composition,
        commit,
        mouse,
        resize,
        dpi,
        focus,
        timer,
        theme,
        close,
    };

    enum class mouse_button : std::uint8_t
    {
        left,
        right,
        middle,
    };

    utility::raw_u16buffer text;
    interop::window_extent size{};
    std::uint32_t dpi{};
    interop::window_offset mouse_x{};
    interop::window_offset mouse_y{};
    interop::window_offset wheel_delta{};
    bool focused : 1 {};
    bool button_down : 1 {};
    bool moved : 1 {};
    bool control : 1 {};
    bool shift : 1 {};
    bool alt : 1 {};
    bool wheel_horizontal : 1 {};
    bool key_down : 1 {true};
    bool key_repeat : 1 {};
    winrt::WindowsUdk::UI::Themes::VisualTheme visual_theme{};
    char16_t character{};
    std::uint16_t virtual_key{};
    std::uint16_t scan_code{};
    std::uint16_t repeat_count{1};
    kind type{};
    mouse_button button{};
};

// 断言字段顺序与紧凑性，而不是写死字节数：text 缓冲的大小取决于标准库配置
// （Release 24 字节、Debug/ASan 32 字节），写死会在 Debug 构建里失败。
static_assert(offsetof(window_input_event, text) == 0);
static_assert(offsetof(window_input_event, size) == sizeof(utility::raw_u16buffer));
static_assert(sizeof(window_input_event) <= sizeof(utility::raw_u16buffer) + 24 + alignof(window_input_event));

// Real-window input source. It owns only the HWND message loop and emits input
// events; TSF/UIA/clipboard and rendering stay in their own future modules.
template <typename Receiver>
class real_window_source
{
  public:
    real_window_source(const config::corehost_config &config, window_launch_options launch, Receiver &receiver) noexcept
        : tsf_{*this}, placement_{launch}, config_{config}, receiver_{receiver}
    {
    }

    real_window_source(const real_window_source &) = delete;
    real_window_source &operator=(const real_window_source &) = delete;

    // 窗口在 start() 里创建；创建前由 app 用初始化后的控制台尺寸与标题设定。
    void set_initial_size(SIZE size) noexcept
    {
        placement_.set_initial_size(size);
    }

    // Resize before ShowWindow so the first visible client area is already
    // based on the monitor's DPI.
    void set_size(SIZE size) noexcept
    {
        assert(hwnd_ != nullptr);
        (void)::SetWindowPos(hwnd_, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void set_initial_title(std::u16string_view title)
    {
        placement_.set_initial_title(title);
    }

    void start()
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{&real_window_source::thread_entry, this, {.name = u"corehost-real-window"}};
        ready_event_.wait();
        if (hwnd_ == nullptr)
        {
            win32::throw_last_error();
        }
    }

    // 当前生效主题（auto 模式由窗口线程订阅 AppVisualTheme 维护）。
    [[nodiscard]] winrt::WindowsUdk::UI::Themes::VisualTheme app_theme() const noexcept
    {
        return theme_.current();
    }

    [[nodiscard]] bool theme_listening() const noexcept
    {
        return theme_.listening();
    }

    void stop_and_join()
    {
        assert(thread_.valid());
        if (hwnd_ != nullptr && ::IsWindow(hwnd_) != FALSE)
        {
            (void)::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
        thread_.join();
    }

    [[nodiscard]] HWND handle() const noexcept
    {
        return hwnd_;
    }

    // 窗口事件由 UI 线程持控制台锁直写，不再经过 mailbox。
    // receiver 指向控制台线程侧的输入入口（real_window_app 的 on_window_input）。
    // user32!TranslateMessageEx 的签名。它在公开头文件里没有声明，
    // 需要按名字解析，因此类型放在这里供成员与调用处共用。
    using translate_message_ex_fn = BOOL(WINAPI *)(const MSG *, UINT);

    // TranslateMessageEx 的标志：不为被输入法消费的按键生成字符消息。
    // 与 ToUnicodeEx 的同名标志取值一致；SDK 头文件里没有定义它。
    static constexpr UINT tm_post_char_breaks = 0x0002;

    // 解析 user32!TranslateMessageEx。该导出自 Windows 10 起一直在 user32 里，
    // 取不到说明运行环境不对，直接断言而不是留个 nullptr 让调用方每次判空。
    [[nodiscard]] static translate_message_ex_fn resolve_translate_message_ex() noexcept
    {
        const auto user32 = ::GetModuleHandleW(L"user32.dll");
        assert(user32 != nullptr);
        const auto entry = reinterpret_cast<translate_message_ex_fn>(::GetProcAddress(user32, "TranslateMessageEx"));
        assert(entry != nullptr);
        return entry;
    }

    // UIA provider installation is owned by the window thread. The app asks
    // the window thread to install the factory after the first grid is ready.
    void enable_uia() noexcept
    {
        if (hwnd_ != nullptr)
        {
            (void)::PostMessageW(hwnd_, wm_app_enable_uia, 0, 0);
        }
        uia_.wait_enabled();
    }

    void notify_text_changed(std::uint64_t epoch) noexcept
    {
        assert(hwnd_ != nullptr && ::GetWindowThreadProcessId(hwnd_, nullptr) == ::GetCurrentThreadId());
        uia_.notify_text_changed(epoch);
    }

    // Shutdown/disconnect must run on the provider's STA. The app posts this
    // request and waits; the window thread disables the factory/root and
    // disconnects the provider outside any SendMessage handling.
    void shutdown_uia() noexcept
    {
        if (!thread_.valid())
        {
            return;
        }
        if (hwnd_ != nullptr && ::IsWindow(hwnd_) != FALSE)
        {
            (void)::PostMessageW(hwnd_, wm_app_shutdown_uia, 0, 0);
        }
        uia_.wait_shutdown();
    }
    void notify_bell(config::bell_mode_full mode) noexcept
    {
        switch (mode)
        {
        case config::bell_mode_full::none:
            break;
        case config::bell_mode_full::auditory:
            (void)::MessageBeep(MB_OK);
            break;
        case config::bell_mode_full::taskbar: {
            FLASHWINFO info{sizeof(FLASHWINFO), handle(), FLASHW_TRAY, 1, 0};
            (void)::FlashWindowEx(&info);
            break;
        }
        case config::bell_mode_full::visual:
        case config::bell_mode_full::window: {
            FLASHWINFO info{sizeof(FLASHWINFO), handle(), FLASHW_ALL, 1, 0};
            (void)::FlashWindowEx(&info);
            break;
        }
        }
    }
    [[nodiscard]] SIZE client_size() const noexcept
    {
        return client_size_.get();
    }
    void set_title(std::u16string_view title) noexcept
    {
        if (hwnd_ != nullptr)
        {
            (void)::SetWindowTextW(hwnd_, win32::as_wide_view(title).c_str());
        }
    }
    void show() noexcept
    {
        if (hwnd_ != nullptr)
        {
            const auto &launch = placement_.launch();
            (void)::ShowWindow(hwnd_, launch.use_show_window ? launch.show_window : SW_SHOWNORMAL);
            (void)::SetForegroundWindow(hwnd_);
            (void)::SetFocus(hwnd_);
        }
    }

    void request_window_visibility(bool visible) noexcept
    {
        if (hwnd_ != nullptr)
        {
            (void)::PostMessageW(hwnd_, wm_app_window_visibility, visible ? TRUE : FALSE, 0);
        }
    }

    void set_minimum_track_size(int width, int height) noexcept
    {
        placement_.set_minimum_track_size(width, height);
    }

    void stop_tsf() noexcept
    {
        std::unique_lock<win32::srwlock> lock{tsf_lock_};
        tsf_.shutdown();
    }

    void set_caret_rect(RECT caret) noexcept
    {
        std::unique_lock<win32::srwlock> lock{tsf_lock_};
        if (tsf_.active())
        {
            tsf_.set_caret_rect(caret);
        }
    }

  private:
    friend class window_tsf_input<real_window_source<Receiver>>;

    // UI 线程持控制台锁把事件直写给控制台；receiver 内部负责加锁。
    // 输入事件不再排队，也就不存在"槽位满时丢弃"。
    void deliver(window_input_event &&event)
    {
        if (receiver_.on_window_input(event))
        {
            ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
    }

    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<real_window_source *>(self)->run();
        return 0;
    }

    void finish_uia() noexcept
    {
        uia_.disconnect();
    }

    void run()
    {
        win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
        // 窗口类名固定即可：类注册是进程内的，同进程多次 RegisterClassExW 由
        // ERROR_CLASS_ALREADY_EXISTS 吸收；不需要把进程 id 拼进类名。
        constexpr const wchar_t *class_name = L"CoreHostRealWindowSource";
        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = &real_window_source::window_proc;
        window_class.hInstance = ::GetModuleHandleW(nullptr);
        window_class.lpszClassName = class_name;
        window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        window_class.hIcon =
            static_cast<HICON>(::LoadImageW(window_class.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                            ::GetSystemMetrics(SM_CXICON), ::GetSystemMetrics(SM_CYICON), LR_SHARED));
        window_class.hIconSm = static_cast<HICON>(::LoadImageW(window_class.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                               ::GetSystemMetrics(SM_CXSMICON),
                                                               ::GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        if (::RegisterClassExW(&window_class) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            finish_uia();
            ready_event_.set();
            return;
        }

        assert(placement_.has_initial_title());
        const auto &launch = placement_.launch();
        const auto initial_size = placement_.initial_size();
        hwnd_ = ::CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | ((config_.window_behavior.opacity < 255) ? WS_EX_LAYERED : 0), class_name,
            utility::as_win32_c_str(placement_.initial_title()), WS_OVERLAPPEDWINDOW,
            launch.use_position ? launch.x : CW_USEDEFAULT, launch.use_position ? launch.y : CW_USEDEFAULT,
            initial_size.cx, initial_size.cy, nullptr, nullptr, window_class.hInstance, this);
        if (hwnd_ == nullptr)
        {
            finish_uia();
            ready_event_.set();
            return;
        }
        if (config_.color.mode == config::theme_mode::auto_mode)
        {
            theme_.start(hwnd_, wm_app_theme_changed);
        }
        ready_event_.set();

        if (config_.ime.tsf_enabled)
        {
            tsf_.start(hwnd_);
        }

        // 消息循环开始前解析一次 user32!TranslateMessageEx（窗口线程内唯一使用者）。
        const auto translate_message_ex = resolve_translate_message_ex();

        MSG message{};
        for (;;)
        {
            // GetMessage is required so a due WM_TIMER can wake an otherwise
            // idle window thread; PeekMessage/WaitMessage does not wake for
            // timers (selection auto-scroll and scrollbar repeat).
            if (::GetMessageW(&message, nullptr, 0, 0) <= 0)
            {
                break;
            }
            // 翻译返回真表示已经投递字符消息，原按键消息不再派发。
            // 只翻译按键按下消息：翻译其它消息（尤其是按键抬起）会额外投递字符消息。
            if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
            {
                ::DispatchMessageW(&message);
            }
            else if (translate_message_ex(&message, tm_post_char_breaks) == FALSE)
            {
                ::DispatchMessageW(&message);
            }
            else if (message.message == WM_SYSKEYDOWN && message.wParam == VK_TAB && (message.lParam & 0x20000000) != 0)
            {
                // Alt+Tab 需要照常派发，保证切换窗口可用。
                ::DispatchMessageW(&message);
            }
            else
            {
                // 翻译吞掉了这条消息（已投递字符消息）：记录其虚拟键与扫描码。
                key_info_.store(message);
            }
        }
        theme_.stop();
        stop_tsf();
        finish_uia();
    }

    // TSF 提交/组词直接到达（与 TSF 回调同一条 HWND 线程），不再经过 mailbox。
    void on_tsf_event(window_tsf_input<real_window_source<Receiver>>::event::kind kind, std::u16string_view text)
    {
        window_input_event event;
        event.type = kind == window_tsf_input<real_window_source<Receiver>>::event::kind::commit
                         ? window_input_event::kind::commit
                         : window_input_event::kind::composition;
        event.text.assign(text.begin(), text.end());
        deliver(std::move(event));
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_CREATE)
        {
            const auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return 0;
        }

        auto *self = reinterpret_cast<real_window_source *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self == nullptr)
        {
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }

        switch (message)
        {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MOUSEMOVE: {
            if (message == WM_LBUTTONDOWN)
            {
                (void)::SetCapture(hwnd);
            }
            else if (message == WM_LBUTTONUP)
            {
                (void)::ReleaseCapture();
            }
            else if (message == WM_MOUSEMOVE)
            {
                if (!self->mouse_tracking_)
                {
                    TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                    self->mouse_tracking_ = ::TrackMouseEvent(&tracking) != FALSE;
                }
            }
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.mouse_x = static_cast<interop::window_offset>(static_cast<short>(LOWORD(lparam)));
            event.mouse_y = static_cast<interop::window_offset>(static_cast<short>(HIWORD(lparam)));
            event.button = window_input_event::mouse_button::left;
            event.moved = message == WM_MOUSEMOVE;
            event.button_down = message != WM_LBUTTONUP && (wparam & MK_LBUTTON) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_TIMER: {
            window_input_event event;
            event.type = window_input_event::kind::timer;
            self->deliver(std::move(event));
            return 0;
        }
        case wm_app_theme_changed: {
            window_input_event event;
            event.type = window_input_event::kind::theme;
            event.visual_theme = static_cast<winrt::WindowsUdk::UI::Themes::VisualTheme>(static_cast<int>(wparam));
            self->deliver(std::move(event));
            return 0;
        }
        case wm_app_window_visibility:
            (void)::ShowWindow(hwnd, wparam != FALSE ? SW_SHOWNOACTIVATE : SW_MINIMIZE);
            return 0;
        case wm_app_enable_uia:
            if constexpr (requires(Receiver &receiver) { receiver.create(); })
            {
                self->uia_.set_factory(self->receiver_);
            }
            self->uia_.signal_enabled();
            return 0;
        case wm_app_shutdown_uia:
            self->finish_uia();
            return 0;
        case WM_MOUSELEAVE: {
            self->mouse_tracking_ = false;
            POINT point{};
            (void)::GetCursorPos(&point);
            (void)::ScreenToClient(hwnd, &point);
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = window_input_event::mouse_button::left;
            event.mouse_x = static_cast<interop::window_offset>(
                std::clamp<LONG>(point.x, std::numeric_limits<interop::window_offset>::min(),
                                 std::numeric_limits<interop::window_offset>::max()));
            event.mouse_y = static_cast<interop::window_offset>(
                std::clamp<LONG>(point.y, std::numeric_limits<interop::window_offset>::min(),
                                 std::numeric_limits<interop::window_offset>::max()));
            event.moved = true;
            event.button_down = (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_CAPTURECHANGED: {
            self->mouse_tracking_ = false;
            return 0;
        }
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            (void)::ScreenToClient(hwnd, &point);
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = window_input_event::mouse_button::middle;
            event.mouse_x = static_cast<interop::window_offset>(point.x);
            event.mouse_y = static_cast<interop::window_offset>(point.y);
            event.wheel_delta = static_cast<interop::window_offset>(GET_WHEEL_DELTA_WPARAM(wparam));
            event.wheel_horizontal = message == WM_MOUSEHWHEEL;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP)
                               ? window_input_event::mouse_button::right
                               : window_input_event::mouse_button::middle;
            event.mouse_x = static_cast<interop::window_offset>(static_cast<short>(LOWORD(lparam)));
            event.mouse_y = static_cast<interop::window_offset>(static_cast<short>(HIWORD(lparam)));
            event.button_down = message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_CHAR: {
            // 按键被翻译吞掉时已记录虚拟键与扫描码；字符消息到达时取回，
            // 没有记录时按扫描码反推虚拟键。组字中不释放记录。
            const auto free_key_info = !(self->config_.ime.tsf_enabled && self->tsf_.composition_active());
            const auto paired = self->key_info_.retrieve(hwnd, free_key_info);
            const auto paired_scan = paired.has_value() ? paired->second : static_cast<std::uint16_t>(HIWORD(lparam));
            const auto paired_key = paired.has_value()
                                        ? paired->first
                                        : static_cast<std::uint16_t>(::MapVirtualKeyW(paired_scan, MAPVK_VSC_TO_VK));
            // 组字期间的字符消息一律丢弃：此时字符由输入法定稿提供。
            if (self->config_.ime.tsf_enabled && self->tsf_.composition_active())
            {
                return 0;
            }
            window_input_event event;
            event.type = window_input_event::kind::text;
            event.character = static_cast<char16_t>(wparam);
            event.virtual_key = paired_key;
            event.scan_code = paired_scan;
            event.repeat_count = static_cast<std::uint16_t>(LOWORD(lparam));
            event.key_repeat = (lparam & 0x40000000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_SYSCHAR: {
            const auto paired = self->key_info_.retrieve(hwnd, true);
            const auto paired_scan = paired.has_value() ? paired->second : static_cast<std::uint16_t>(HIWORD(lparam));
            const auto paired_key = paired.has_value()
                                        ? paired->first
                                        : static_cast<std::uint16_t>(::MapVirtualKeyW(paired_scan, MAPVK_VSC_TO_VK));
            const bool control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            window_input_event event;
            event.type = control ? window_input_event::kind::text : window_input_event::kind::key;
            event.character = static_cast<char16_t>(wparam);
            event.virtual_key = paired_key;
            event.scan_code = paired_scan;
            event.repeat_count = static_cast<std::uint16_t>(LOWORD(lparam));
            event.key_repeat = (lparam & 0x40000000) != 0;
            event.control = control;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const bool control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            window_input_event event;
            event.type = window_input_event::kind::key;
            event.virtual_key = static_cast<std::uint16_t>(wparam);
            event.scan_code = static_cast<std::uint16_t>(HIWORD(lparam));
            event.repeat_count = static_cast<std::uint16_t>(LOWORD(lparam));
            event.key_repeat = (lparam & 0x40000000) != 0;
            event.control = control;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = alt;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            const bool control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            window_input_event event;
            event.type = window_input_event::kind::key;
            event.virtual_key = static_cast<std::uint16_t>(wparam);
            event.scan_code = static_cast<std::uint16_t>(HIWORD(lparam));
            event.repeat_count = static_cast<std::uint16_t>(LOWORD(lparam));
            event.key_down = false;
            event.control = control;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = alt;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_DPICHANGED: {
            const auto dpi = static_cast<std::uint32_t>(LOWORD(wparam));
            const auto *suggested = reinterpret_cast<const RECT *>(lparam);
            (void)::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                                 suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            RECT client{};
            if (::GetClientRect(hwnd, &client) != FALSE)
            {
                const auto width = std::clamp(client.right, 0L,
                                              static_cast<LONG>(std::numeric_limits<interop::window_dimension>::max()));
                const auto height = std::clamp(
                    client.bottom, 0L, static_cast<LONG>(std::numeric_limits<interop::window_dimension>::max()));
                const auto size = interop::window_extent{static_cast<interop::window_dimension>(width),
                                                         static_cast<interop::window_dimension>(height)};
                self->client_size_.set(size);
                window_input_event event;
                event.type = window_input_event::kind::dpi;
                event.dpi = dpi;
                event.size = size;
                self->deliver(std::move(event));
            }
            return 0;
        }
        case WM_SIZE: {
            const auto width = LOWORD(lparam);
            const auto height = HIWORD(lparam);
            assert(width <= std::numeric_limits<interop::window_dimension>::max());
            assert(height <= std::numeric_limits<interop::window_dimension>::max());
            const auto size = interop::window_extent{static_cast<interop::window_dimension>(width),
                                                     static_cast<interop::window_dimension>(height)};
            self->client_size_.set(size);
            window_input_event event;
            event.type = window_input_event::kind::resize;
            event.size = size;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            window_input_event event;
            event.type = window_input_event::kind::focus;
            event.focused = message == WM_SETFOCUS;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto *info = reinterpret_cast<MINMAXINFO *>(lparam);
            const auto minimum_width = self->placement_.minimum_track_width();
            const auto minimum_height = self->placement_.minimum_track_height();
            if (minimum_width > 0)
            {
                info->ptMinTrackSize.x = std::max<LONG>(info->ptMinTrackSize.x, minimum_width);
            }
            if (minimum_height > 0)
            {
                info->ptMinTrackSize.y = std::max<LONG>(info->ptMinTrackSize.y, minimum_height);
            }
            return 0;
        }
        case WM_CLOSE: {
            window_input_event event;
            event.type = window_input_event::kind::close;
            self->deliver(std::move(event));
            ::DestroyWindow(hwnd);
            return 0;
        }
        case WM_GETOBJECT: {
            if (const auto handled = self->uia_.handle_get_object(hwnd, wparam, lparam))
            {
                return *handled;
            }
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
        default:
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }

    window_uia_root_state uia_;
    bool mouse_tracking_{};
    HWND hwnd_{};
    window_tsf_input<real_window_source<Receiver>> tsf_;
    window_theme_listener theme_;
    win32::srwlock tsf_lock_;
    win32::event ready_event_{win32::create_tag, true, false};
    window_placement_state placement_;
    const config::corehost_config &config_;
    Receiver &receiver_;
    win32::basic_thread thread_;
    window_client_size_state client_size_;
    window_key_info_table key_info_;
};

} // namespace corehost::window
