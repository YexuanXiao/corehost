#pragma once

// ── Win32 event (synchronization object) RAII wrapper ──────────
//
// Provides a standard-library-style RAII wrapper around Win32
// manual-reset and auto-reset events created via CreateEventW.
//
// Design:
// - Move-only (no copy).
// - Throws win32::error on failure.
// - Compatible with win32::handle_view for wait APIs.
//
// Replaces wil::unique_event_nothrow. Unlike the WIL version,
// this wrapper throws on failure instead of silently returning
// an invalid handle.

#include "win32/handle.hpp"
#include "win32/error.hpp"
#include "win32/string.hpp"
#include "win32/tags.hpp"
#include "win32/wait.hpp"

#include <Windows.h>

#include <cassert>

namespace win32
{

// Non-owning event handle. Same relationship to event as handle_view is to handle.
class event_view : public handle_view
{
  public:
    constexpr event_view() noexcept = default;

    explicit constexpr event_view(HANDLE value) noexcept : handle_view(value)
    {
    }

    constexpr event_view(const handle_view &other) noexcept : handle_view(other)
    {
    }

    // Signal the event. Failure is an internal contract violation: the caller
    // only holds a view after the owner created a valid event.
    void set() const noexcept
    {
        [[maybe_unused]] const BOOL ok = ::SetEvent(get());
        assert(ok != FALSE);
    }

    void reset() const noexcept
    {
        [[maybe_unused]] const BOOL ok = ::ResetEvent(get());
        assert(ok != FALSE);
    }

    void wait() const
    {
        [[maybe_unused]] const auto result = win32::wait_one(*this, INFINITE);
        assert(result.signaled());
    }
};

// ── Event RAII wrapper ─────────────────────────────────────────
//
// Usage:
//   // Create a new event:
//   win32::event ev{win32::create_tag, true, false}; // manual-reset, unsignaled
//
//   // Open an existing named event:
//   win32::event ev{win32::open_tag, L"Global\\MyEvent", EVENT_ALL_ACCESS};
//
//   ev.wait();
//   ev.set();
//   ev.reset();
class event
{
  public:
    // ── Create new event ────────────────────────────────────
    event(create_tag_t /*tag*/, bool manual_reset, bool initial_state, win32::u16cstring_view name = {})
    {
        HANDLE raw = ::CreateEventW(nullptr, manual_reset ? TRUE : FALSE, initial_state ? TRUE : FALSE,
                                    win32::as_wide_view(name).c_str());
        if (raw == nullptr)
            win32::throw_last_error();
        _handle = win32::handle{raw};
    }

    // ── Open existing named event ───────────────────────────
    event(open_tag_t /*tag*/, win32::u16cstring_view name, DWORD desired_access = EVENT_ALL_ACCESS,
          bool inherit_handle = false)
    {
        HANDLE raw = ::OpenEventW(desired_access, inherit_handle ? TRUE : FALSE, win32::as_wide_view(name).c_str());
        if (raw == nullptr)
        {
            win32::throw_last_error();
        }
        _handle = win32::handle{raw};
    }

    // ── Default (no-event) ───────────────────────────────────
    event() noexcept = default;

    explicit event(win32::handle owned_handle) noexcept : _handle(std::move(owned_handle))
    {
    }

    constexpr event(std::nullptr_t) noexcept
    {
    }

    ~event() noexcept = default;

    event(const event &) = delete;
    event &operator=(const event &) = delete;

    event(event &&) noexcept = default;
    event &operator=(event &&) noexcept = default;

    // ── Access ───────────────────────────────────────────────
    [[nodiscard]] bool valid() const noexcept
    {
        return _handle.valid();
    }

    [[nodiscard]] win32::event_view view() const noexcept
    {
        return win32::event_view{_handle.get()};
    }

    [[nodiscard]] HANDLE get() const noexcept
    {
        return _handle.get();
    }

    [[nodiscard]] HANDLE *put() noexcept
    {
        return _handle.put();
    }

    // ── Operations ───────────────────────────────────────────

    // Signal the event (SetEvent). A valid owned event cannot fail; failure is
    // an internal contract violation, so assert instead of throwing.
    void set() noexcept
    {
        [[maybe_unused]] const BOOL ok = ::SetEvent(_handle.get());
        assert(ok != FALSE);
    }

    // Unsignal the event (ResetEvent).
    void reset() noexcept
    {
        [[maybe_unused]] const BOOL ok = ::ResetEvent(_handle.get());
        assert(ok != FALSE);
    }

    // Wait until this event is signaled.
    void wait() const
    {
        [[maybe_unused]] const auto result = win32::wait_one(*this, INFINITE);
        assert(result.signaled());
    }

    void lock()
    {
        wait();
    }

    void unlock()
    {
        set();
    }

    // Close and destroy the event handle.
    void clear() noexcept
    {
        _handle = win32::handle{};
    }

    // Release ownership of the handle (caller must close it).
    void *release() noexcept
    {
        return _handle.release();
    }

    constexpr operator handle_view() noexcept
    {
        return _handle.view();
    }

  private:
    win32::handle _handle{};
};

} // namespace win32
