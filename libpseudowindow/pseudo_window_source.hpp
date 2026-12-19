#pragma once

#include "win32/error.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cassert>
#include <cstdlib>
#include <atomic>

namespace corehost::conptyio
{

// Message-only pseudo window used by GetConsoleWindow. The window runs on its
// own thread and never touches console state directly: visibility and close
// requests are published through events, and the session loop consumes them.
class pseudo_window_source
{
  public:
    explicit pseudo_window_source(win32::handle_view server = {})
        : server_{server}, ready_event_{win32::create_tag, true, false},
          close_requested_event_{win32::create_tag, true, false}
    {
    }

    pseudo_window_source(const pseudo_window_source &) = delete;
    pseudo_window_source &operator=(const pseudo_window_source &) = delete;

    void start()
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{&pseudo_window_source::thread_entry, this, {.name = u"corehost-window"}};
        ready_event_.wait();
    }

    void stop_and_join()
    {
        assert(thread_.valid());
        assert(hwnd_ != nullptr);
        if (::IsWindow(hwnd_) != FALSE)
        {
            if (::PostMessageW(hwnd_, wm_stop_thread, 0, 0) == FALSE)
            {
                win32::throw_last_error();
            }
        }
        thread_.join();
    }

    [[nodiscard]] HWND handle() const noexcept
    {
        return hwnd_;
    }

    [[nodiscard]] win32::event_view close_requested_event() const noexcept
    {
        return close_requested_event_.view();
    }

    [[nodiscard]] win32::event_view visibility_event() const noexcept
    {
        return visibility_event_.view();
    }

    [[nodiscard]] const std::atomic<bool> &visible_state() const noexcept
    {
        return visible_;
    }

    [[nodiscard]] bool visible() const noexcept
    {
        return visible_.load(std::memory_order_relaxed);
    }

    void show(bool visible)
    {
        set_visibility(visible);
    }

    void set_visibility(bool visible)
    {
        if (::IsWindow(hwnd_) == FALSE)
        {
            return;
        }
        if (::PostMessageW(hwnd_, wm_set_visibility, visible ? TRUE : FALSE, 0) == FALSE)
        {
            win32::throw_last_error();
        }
    }

    void set_parent(HWND parent)
    {
        set_owner(parent);
    }

    void set_owner(HWND owner)
    {
        if (::IsWindow(hwnd_) == FALSE)
        {
            return;
        }
        if (::PostMessageW(hwnd_, wm_set_owner, reinterpret_cast<WPARAM>(owner), 0) == FALSE)
        {
            win32::throw_last_error();
        }
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<pseudo_window_source *>(self)->run();
        return 0;
    }

    void run()
    {
        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = &pseudo_window_source::window_proc;
        window_class.hInstance = nullptr;
        window_class.lpszClassName = class_name_;
        window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        if (::RegisterClassExW(&window_class) == 0)
        {
            ready_event_.set();
            win32::throw_last_error();
        }

        const HWND created =
            ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, class_name_,
                              L"corehost (Core Console Host)", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, this);
        if (created == nullptr)
        {
            ready_event_.set();
            win32::throw_last_error();
        }

        hwnd_ = created;
        ready_event_.set();

        MSG message{};
        for (;;)
        {
            const BOOL result = ::GetMessageW(&message, nullptr, 0, 0);
            if (result == 0)
            {
                break;
            }
            if (result == -1)
            {
                win32::throw_last_error();
            }
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_CREATE)
        {
            const auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return 0;
        }

        auto *self = reinterpret_cast<pseudo_window_source *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self == nullptr)
        {
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }

        switch (message)
        {
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED || wparam == SIZE_RESTORED)
            {
                self->on_visibility_changed();
            }
            return 0;
        case WM_SHOWWINDOW:
            if (!self->suppress_visibility_ && self->hwnd_ != nullptr)
            {
                self->visible_.store(wparam != FALSE, std::memory_order_relaxed);
                self->visibility_event_.set();
            }
            if (lparam == 0)
            {
                self->on_visibility_changed();
            }
            return 0;
        case wm_set_owner:
            ::SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, static_cast<LONG_PTR>(wparam));
            return 0;
        case wm_set_visibility:
            self->suppress_visibility_ = true;
            ::ShowWindow(hwnd, wparam != 0 ? SW_SHOWNOACTIVATE : SW_MINIMIZE);
            self->suppress_visibility_ = false;
            return 0;
        case WM_CLOSE:
            self->close_requested_event_.set();
            self->cancel_server_io();
            return 0;
        case wm_stop_thread:
            ::PostQuitMessage(0);
            return 0;
        case WM_ACTIVATE: {
            const auto owner = reinterpret_cast<HWND>(::GetWindowLongPtrW(hwnd, GWLP_HWNDPARENT));
            if (owner != nullptr && ::IsWindow(owner) != FALSE)
            {
                ::SetFocus(owner);
            }
            return 0;
        }
        case WM_GETOBJECT:
            return 0;
        default:
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }

    void on_visibility_changed() noexcept
    {
        if (suppress_visibility_)
        {
            return;
        }
        // CreateWindowExW sends WM_SIZE before it returns, while hwnd_ is
        // still null; only cancel server I/O once the handle is published.
        if (hwnd_ != nullptr)
        {
            cancel_server_io();
        }
    }

    void cancel_server_io() const noexcept
    {
        if (!server_.valid())
        {
            return;
        }
        if (::CancelIoEx(server_.get(), nullptr) != FALSE)
        {
            return;
        }
        if (win32::get_last_error() == win32::error::not_found)
        {
            return;
        }
        std::abort();
    }

    static constexpr UINT wm_stop_thread = WM_APP + 1;
    static constexpr UINT wm_set_visibility = WM_APP + 2;
    static constexpr UINT wm_set_owner = WM_APP + 3;
    static constexpr const wchar_t *class_name_ = L"CoreHostPseudoConsoleWindow";

    win32::handle_view server_;
    win32::event ready_event_;
    win32::event close_requested_event_;
    win32::event visibility_event_{win32::create_tag, false, false};
    std::atomic<bool> visible_{};
    win32::basic_thread thread_;
    HWND hwnd_{};
    bool suppress_visibility_{};
};

} // namespace corehost::conptyio
