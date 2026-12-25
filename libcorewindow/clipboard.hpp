#pragma once

#include <Windows.h>

#include "win32/global_memory.hpp"
#include "win32/string.hpp"

#include <cstddef>
#include <cstring>
#include <utility>

namespace corehost::window
{
class clipboard_lock
{
  public:
    explicit clipboard_lock(HWND owner) noexcept : opened_{::OpenClipboard(owner) != FALSE}
    {
    }
    ~clipboard_lock()
    {
        if (opened_)
        {
            ::CloseClipboard();
        }
    }

    clipboard_lock(const clipboard_lock &) = delete;
    clipboard_lock &operator=(const clipboard_lock &) = delete;

    [[nodiscard]] bool opened() const noexcept
    {
        return opened_;
    }

  private:
    bool opened_{};
};

class clipboard_text
{
  public:
    clipboard_text() = default;
    explicit clipboard_text(HANDLE data) noexcept : lock_{static_cast<HGLOBAL>(data)}
    {
        const auto *text = static_cast<const char16_t *>(lock_.get());
        if (text == nullptr)
        {
            return;
        }
        const auto bytes = ::GlobalSize(lock_.handle());
        const auto units = bytes / sizeof(char16_t);
        if (units == 0 || text[units - 1] != 0)
        {
            return;
        }
        length_ = units;
        while (length_ > 0 && text[length_ - 1] == 0)
        {
            --length_;
        }
        text_ = text;
    }

    ~clipboard_text() = default;

    clipboard_text(const clipboard_text &) = delete;
    clipboard_text &operator=(const clipboard_text &) = delete;

    clipboard_text(clipboard_text &&other) noexcept
        : lock_{std::move(other.lock_)}, text_{other.text_}, length_{other.length_}
    {
        other.text_ = nullptr;
        other.length_ = 0;
    }
    clipboard_text &operator=(clipboard_text &&) = delete;

    [[nodiscard]] bool valid() const noexcept
    {
        return text_ != nullptr;
    }
    [[nodiscard]] win32::u16cstring_view view() const noexcept
    {
        return {text_, length_};
    }

  private:
    win32::global_lock lock_;
    const char16_t *text_{};
    std::size_t length_{};
};

class clipboard
{
  public:
    explicit clipboard(HWND owner) noexcept : lock_{owner}
    {
    }

    clipboard(const clipboard &) = delete;
    clipboard &operator=(const clipboard &) = delete;

    [[nodiscard]] bool opened() const noexcept
    {
        return lock_.opened();
    }

    [[nodiscard]] clipboard_text read_text() const
    {
        if (!opened())
        {
            return {};
        }
        return clipboard_text{::GetClipboardData(CF_UNICODETEXT)};
    }

    [[nodiscard]] bool write_text(win32::u16cstring_view text) const
    {
        if (!opened())
        {
            return false;
        }
        const auto bytes = (text.size() + 1) * sizeof(char16_t);
        win32::global_memory memory{static_cast<HGLOBAL>(::GlobalAlloc(GMEM_MOVEABLE, bytes))};
        if (!memory.valid())
        {
            return false;
        }
        {
            win32::global_lock lock{memory.get()};
            auto *destination = static_cast<char16_t *>(lock.get());
            if (destination == nullptr)
            {
                return false;
            }
            std::memcpy(destination, text.data(), text.size() * sizeof(char16_t));
            destination[text.size()] = 0;
        }
        if (::EmptyClipboard() == FALSE || ::SetClipboardData(CF_UNICODETEXT, memory.get()) == nullptr)
        {
            return false;
        }
        (void)memory.release();
        return true;
    }

  private:
    clipboard_lock lock_;
};
} // namespace corehost::window