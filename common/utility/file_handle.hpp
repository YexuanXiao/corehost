#pragma once

#include <cstdio>
#include <utility>

namespace utility
{

// Move-only owner for a C runtime FILE*. Closes in the destructor; call release()
// only when ownership is transferred to a C API.
class file_handle
{
  public:
    file_handle() noexcept = default;

    explicit file_handle(FILE *file) noexcept : file_{file}
    {
    }

    ~file_handle() noexcept
    {
        reset();
    }

    file_handle(const file_handle &) = delete;
    file_handle &operator=(const file_handle &) = delete;

    file_handle(file_handle &&other) noexcept : file_{other.release()}
    {
    }

    file_handle &operator=(file_handle &&other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] FILE *get() const noexcept
    {
        return file_;
    }

    [[nodiscard]] bool valid() const noexcept
    {
        return file_ != nullptr;
    }

    [[nodiscard]] FILE *release() noexcept
    {
        return std::exchange(file_, nullptr);
    }

    [[nodiscard]] bool close() noexcept
    {
        if (file_ == nullptr)
        {
            return true;
        }
        const auto result = std::fclose(file_) == 0;
        file_ = nullptr;
        return result;
    }

    void reset(FILE *file = nullptr) noexcept
    {
        if (file_ != nullptr)
        {
            (void)std::fclose(file_);
        }
        file_ = file;
    }

  private:
    FILE *file_{};
};

} // namespace utility
