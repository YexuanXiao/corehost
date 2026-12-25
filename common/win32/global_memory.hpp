#pragma once

#include <Windows.h>

#include <utility>

namespace win32
{

// Move-only owner for an HGLOBAL allocated with GlobalAlloc. Releases with
// GlobalFree in the destructor; call release() only when ownership is
// transferred to a Win32 API (for example SetClipboardData on success).
class global_memory
{
  public:
    global_memory() noexcept = default;

    explicit global_memory(HGLOBAL memory) noexcept : memory_{memory}
    {
    }

    ~global_memory() noexcept
    {
        reset();
    }

    global_memory(const global_memory &) = delete;
    global_memory &operator=(const global_memory &) = delete;

    global_memory(global_memory &&other) noexcept : memory_{other.release()}
    {
    }

    global_memory &operator=(global_memory &&other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] HGLOBAL get() const noexcept
    {
        return memory_;
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return memory_ != nullptr;
    }

    [[nodiscard]] HGLOBAL release() noexcept
    {
        return std::exchange(memory_, nullptr);
    }

    void reset(HGLOBAL memory = nullptr) noexcept
    {
        if (memory_ != nullptr)
        {
            ::GlobalFree(memory_);
        }
        memory_ = memory;
    }

  private:
    HGLOBAL memory_{};
};

// Move-only GlobalLock/GlobalUnlock guard. It never frees the HGLOBAL; it only
// owns the lock state.
class global_lock
{
  public:
    global_lock() noexcept = default;

    explicit global_lock(HGLOBAL memory) noexcept
        : memory_{memory}, data_{memory != nullptr ? ::GlobalLock(memory) : nullptr}
    {
    }

    ~global_lock() noexcept
    {
        unlock();
    }

    global_lock(const global_lock &) = delete;
    global_lock &operator=(const global_lock &) = delete;

    global_lock(global_lock &&other) noexcept : memory_{other.memory_}, data_{other.data_}
    {
        other.memory_ = nullptr;
        other.data_ = nullptr;
    }

    global_lock &operator=(global_lock &&other) noexcept
    {
        if (this != &other)
        {
            unlock();
            memory_ = other.memory_;
            data_ = other.data_;
            other.memory_ = nullptr;
            other.data_ = nullptr;
        }
        return *this;
    }

    [[nodiscard]] void *get() const noexcept
    {
        return data_;
    }

    [[nodiscard]] HGLOBAL handle() const noexcept
    {
        return memory_;
    }

    void unlock() noexcept
    {
        if (data_ != nullptr)
        {
            ::GlobalUnlock(memory_);
            data_ = nullptr;
        }
    }

  private:
    HGLOBAL memory_{};
    void *data_{};
};

} // namespace win32
