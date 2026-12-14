#pragma once

#include "libconfig/config.hpp"
#include "libinterop/window_geometry.hpp"
#include "window_tsf_input.hpp"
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
#include <cstdio>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include "utility/raw_buffer.hpp"

inline constexpr UINT wm_app_theme_changed = WM_APP + 0x314;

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
    bool focused{};
    bool button_down{};
    bool moved{};
    bool control{};
    bool shift{};
    bool alt{};
    winrt::WindowsUdk::UI::Themes::VisualTheme visual_theme{};
    char16_t character{};
    std::uint16_t virtual_key{};
    std::uint16_t scan_code{};
    kind type{};
    mouse_button button{};
};

// 断言字段顺序与紧凑性，而不是写死字节数：text 缓冲的大小取决于标准库配置
// （Release 24 字节、Debug/ASan 32 字节），写死会在 Debug 构建里失败。
static_assert(offsetof(window_input_event, text) == 0);
static_assert(offsetof(window_input_event, size) == sizeof(utility::raw_u16buffer));
static_assert(sizeof(window_input_event) <= sizeof(utility::raw_u16buffer) + 24 + alignof(window_input_event));

// Initial window placement taken from STARTUPINFO or CONSOLE_SERVER_MSG.
// Pixel sizes and lnk/registry settings are intentionally not represented here.
struct window_launch_options
{
    bool use_position{};
    int x{CW_USEDEFAULT};
    int y{CW_USEDEFAULT};
    bool use_show_window{};
    WORD show_window{SW_SHOWNORMAL};

    [[nodiscard]] static window_launch_options from_startup_info(const STARTUPINFOW &startup) noexcept
    {
        window_launch_options options;
        if ((startup.dwFlags & STARTF_USEPOSITION) != 0)
        {
            options.use_position = true;
            options.x = static_cast<int>(startup.dwX);
            options.y = static_cast<int>(startup.dwY);
        }
        if ((startup.dwFlags & STARTF_USESHOWWINDOW) != 0)
        {
            options.use_show_window = true;
            options.show_window = startup.wShowWindow;
        }
        return options;
    }
};

// Real-window input source. It owns only the HWND message loop and emits input
// events; TSF/UIA/clipboard and rendering stay in their own future modules.
template <typename Receiver>
class real_window_source
{
  public:
    real_window_source(const config::corehost_config &config, window_launch_options launch, Receiver &receiver) noexcept
        : tsf_{*this}, config_{config}, receiver_{receiver}, launch_{launch}
    {
    }

    real_window_source(const real_window_source &) = delete;
    real_window_source &operator=(const real_window_source &) = delete;

    // 窗口在 start() 里创建；创建前由 app 用初始化后的控制台尺寸与标题设定。
    void set_initial_size(SIZE size) noexcept
    {
        initial_size_ = size;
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
        initial_title_storage_.assign(title);
        initial_title_ = {initial_title_storage_.data(), initial_title_storage_.size()};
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
        return app_theme_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool theme_listening() const noexcept
    {
        return static_cast<bool>(app_theme_token_);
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

    using uia_create_fn = IRawElementProviderSimple *(*)(void *);

    template <typename Factory>
    void set_uia_factory(Factory &factory) noexcept
    {
        uia_factory_context_ = &factory;
        uia_factory_ = [](void *context) -> IRawElementProviderSimple * {
            return static_cast<Factory *>(context)->create();
        };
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
        const auto size = interop::unpack_window_extent(client_size_.load(std::memory_order_relaxed));
        return SIZE{static_cast<LONG>(size.width), static_cast<LONG>(size.height)};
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
            (void)::ShowWindow(hwnd_, launch_.use_show_window ? launch_.show_window : SW_SHOWNORMAL);
            (void)::SetForegroundWindow(hwnd_);
            (void)::SetFocus(hwnd_);
        }
    }

    void set_minimum_track_size(int width, int height) noexcept
    {
        minimum_track_width_ = std::max(width, 0);
        minimum_track_height_ = std::max(height, 0);
    }

    void set_uia_root(IRawElementProviderSimple *root) noexcept
    {
        if (uia_root_.get() == root)
        {
            return;
        }
        uia_root_ = nullptr;
        if (root != nullptr)
        {
            root->AddRef();
            uia_root_.attach(root);
        }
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
            ready_event_.set();
            return;
        }

        assert(!initial_title_.empty());
        hwnd_ = ::CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | ((config_.window_behavior.opacity < 255) ? WS_EX_LAYERED : 0), class_name,
            utility::as_win32_c_str(initial_title_), WS_OVERLAPPEDWINDOW,
            launch_.use_position ? launch_.x : CW_USEDEFAULT, launch_.use_position ? launch_.y : CW_USEDEFAULT,
            initial_size_.cx, initial_size_.cy, nullptr, nullptr, window_class.hInstance, this);
        if (hwnd_ == nullptr)
        {
            ready_event_.set();
            return;
        }
        if (config_.color.mode == config::theme_mode::auto_mode)
        {
            start_app_theme_listener();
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
                store_key_info(message);
            }
        }
        stop_app_theme_listener();
        stop_tsf();
    }

    // 只在值变化时更新；首次读取、注册后的复核与事件回调共用。
    bool update_app_theme(winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        return app_theme_.exchange(theme, std::memory_order_acq_rel) != theme;
    }

    void notify_app_theme_changed(winrt::WindowsUdk::UI::Themes::VisualTheme theme) noexcept
    {
        (void)::PostMessageW(
            hwnd_, wm_app_theme_changed,
            static_cast<WPARAM>(static_cast<std::underlying_type_t<winrt::WindowsUdk::UI::Themes::VisualTheme>>(theme)),
            0);
    }

    void start_app_theme_listener()
    {
        using winrt::WindowsUdk::UI::Themes::AppVisualTheme;
        using winrt::WindowsUdk::UI::Themes::VisualTheme;
        update_app_theme(AppVisualTheme::Current());
        app_theme_token_ = AppVisualTheme::Changed([this](VisualTheme theme) {
            if (update_app_theme(theme))
            {
                notify_app_theme_changed(theme);
            }
        });
        // 首次读取与注册之间可能已经切换：再读一次，保证初始值不是旧的。
        update_app_theme(AppVisualTheme::Current());
        LOG2("app theme listener theme=%d", static_cast<int>(app_theme_.load(std::memory_order_relaxed)));
    }

    void stop_app_theme_listener()
    {
        if (!app_theme_token_)
        {
            return;
        }
        winrt::WindowsUdk::UI::Themes::AppVisualTheme::Changed(app_theme_token_);
        app_theme_token_ = {};
    }

    // 翻译吞掉按键消息后，记录其虚拟键与扫描码；同一窗口复用同一格。
    void store_key_info(const MSG &message) noexcept
    {
        for (auto &info : key_info_)
        {
            if (info.window == nullptr || info.window == message.hwnd)
            {
                info.window = message.hwnd;
                info.virtual_key = static_cast<std::uint16_t>(message.wParam);
                info.scan_code = static_cast<std::uint16_t>(HIWORD(message.lParam));
                return;
            }
        }
    }

    // 取回并（可选）释放该窗口的按键信息；没有记录时返回空。
    [[nodiscard]] std::optional<std::pair<std::uint16_t, std::uint16_t>> retrieve_key_info(HWND window,
                                                                                           bool release) noexcept
    {
        for (auto &info : key_info_)
        {
            if (info.window == window)
            {
                const auto result = std::pair{info.virtual_key, info.scan_code};
                if (release)
                {
                    info.window = nullptr;
                }

                return result;
            }
        }

        return std::nullopt;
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
                TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                (void)::TrackMouseEvent(&tracking);
            }
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.mouse_x = static_cast<interop::window_offset>(LOWORD(lparam));
            event.mouse_y = static_cast<interop::window_offset>(HIWORD(lparam));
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
        case WM_MOUSELEAVE: {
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
            self->deliver(std::move(event));
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            (void)::ScreenToClient(hwnd, &point);
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = window_input_event::mouse_button::middle;
            event.mouse_x = static_cast<interop::window_offset>(point.x);
            event.mouse_y = static_cast<interop::window_offset>(point.y);
            event.wheel_delta = static_cast<interop::window_offset>(GET_WHEEL_DELTA_WPARAM(wparam));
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
            event.mouse_x = static_cast<interop::window_offset>(LOWORD(lparam));
            event.mouse_y = static_cast<interop::window_offset>(HIWORD(lparam));
            event.button_down = message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_CHAR: {
            // 按键被翻译吞掉时已记录虚拟键与扫描码；字符消息到达时取回，
            // 没有记录时按扫描码反推虚拟键。组字中不释放记录。
            const auto free_key_info = !(self->config_.ime.tsf_enabled && self->tsf_.composition_active());
            const auto paired = self->retrieve_key_info(hwnd, free_key_info);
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
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            self->deliver(std::move(event));
            return 0;
        }
        case WM_SYSCHAR: {
            const auto paired = self->retrieve_key_info(hwnd, true);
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
                self->client_size_.store(interop::pack_window_extent(size), std::memory_order_relaxed);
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
            self->client_size_.store(interop::pack_window_extent(size), std::memory_order_relaxed);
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
            if (self->minimum_track_width_ > 0)
            {
                info->ptMinTrackSize.x = std::max<LONG>(info->ptMinTrackSize.x, self->minimum_track_width_);
            }
            if (self->minimum_track_height_ > 0)
            {
                info->ptMinTrackSize.y = std::max<LONG>(info->ptMinTrackSize.y, self->minimum_track_height_);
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
        case WM_GETOBJECT:
            if (self->uia_root_.get() == nullptr && self->uia_factory_ != nullptr)
            {
                self->set_uia_root(self->uia_factory_(self->uia_factory_context_));
            }
            if (self->uia_root_.get() != nullptr && static_cast<LONG>(lparam) == UiaRootObjectId)
            {
                return ::UiaReturnRawElementProvider(hwnd, wparam, lparam, self->uia_root_.get());
            }
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
        default:
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }

    winrt::com_ptr<IRawElementProviderSimple> uia_root_;
    uia_create_fn uia_factory_{};
    void *uia_factory_context_{};
    HWND hwnd_{};
    window_tsf_input<real_window_source<Receiver>> tsf_;
    std::atomic<winrt::WindowsUdk::UI::Themes::VisualTheme> app_theme_{
        winrt::WindowsUdk::UI::Themes::VisualTheme::Dark};
    // 事件 token 的 0 值即 event_token{}：同时作为“已注册”的哨位。
    winrt::event_token app_theme_token_{};
    win32::srwlock tsf_lock_;
    win32::event ready_event_{win32::create_tag, true, false};
    const config::corehost_config &config_;
    Receiver &receiver_;
    win32::basic_thread thread_;
    SIZE initial_size_{};
    std::atomic<std::uint32_t> client_size_{};
    window_launch_options launch_;
    std::u16string initial_title_storage_;
    win32::u16cstring_view initial_title_;
    int minimum_track_width_{};
    int minimum_track_height_{};

    // 按键信息表：容量固定，按窗口句柄索引。
    struct console_key_info
    {
        HWND window{};
        std::uint16_t virtual_key{};
        std::uint16_t scan_code{};
    };

    static constexpr std::size_t max_key_info = 32;
    std::array<console_key_info, max_key_info> key_info_{};
};

} // namespace corehost::window
