#pragma once

#include <cstdint>

namespace corehost::vtstate
{

// VT 载体已经告知宿主的光标位置（相对 viewport 左上角）。
// 这是"输出进度"，不是控制台状态：只有字节终端需要它来省掉冗余的 CUP，
// 窗口模式没有这个概念。它由载体自己持有，随载体生命周期存在。
class terminal_progress
{
  public:
    [[nodiscard]] bool valid() const noexcept
    {
        return valid_;
    }

    [[nodiscard]] std::int32_t x() const noexcept
    {
        return x_;
    }

    [[nodiscard]] std::int32_t y() const noexcept
    {
        return y_;
    }

    void note(std::int32_t x, std::int32_t y) noexcept
    {
        x_ = x;
        y_ = y;
        valid_ = true;
    }

    void invalidate() noexcept
    {
        valid_ = false;
    }

  private:
    bool valid_{};
    std::int32_t x_{};
    std::int32_t y_{};
};

} // namespace corehost::vtstate
