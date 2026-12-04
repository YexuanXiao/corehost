#pragma once

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/srwlock.hpp"

#include <cstdint>

namespace corehost::console
{

// 控制台状态的唯一读写通道。设计见 iomodel.md。
//
// 约定：
// - screen / console_state / input_queue 只在持有 lock() 时访问；
// - 串行性由 lock() 提供，与线程绑定无关：谁持锁谁执行控制台 IO；同一时刻只有一个持有者。写完调用 bump_damage()；
// - 读取者（渲染线程、UIA）持共享锁只做"取自己需要的状态"，不得在锁内做
//   字形解析、GPU 提交或 Present；
// - 锁内禁止任何阻塞调用（ConDrv IOCTL、管道读写、等待其它事件）。
//
// damage_epoch_ 是计数器而不是队列：无论积压多少次写入，都只表达"有新内容"，
// 因此不存在可积压的对象。
//
// damage_event 是**自动复位**事件：等待方取走信号即清除，多次 bump 自然合并
// 成一次唤醒，读取者不必（也不能）显式 reset，否则会丢失唤醒。
class console_shared_state
{
  public:
    console_shared_state() : damage_event_{win32::create_tag, false, false}
    {
    }

    console_shared_state(const console_shared_state &) = delete;
    console_shared_state &operator=(const console_shared_state &) = delete;

    [[nodiscard]] win32::srwlock &lock() noexcept
    {
        return lock_;
    }

    // 控制台线程持独占锁调用。一次 drain 只发一次通知：突发输入合并成一次
    // 唤醒，渲染线程每轮最多取一次状态。
    void bump_damage() noexcept
    {
        ++damage_epoch_;
        damage_event_.set();
    }

    // 渲染线程持锁读取后，用自己记录的上次 epoch 判重。
    [[nodiscard]] std::uint64_t damage_epoch() const noexcept
    {
        return damage_epoch_;
    }

    [[nodiscard]] win32::handle_view damage_event() const noexcept
    {
        return damage_event_.view();
    }

  private:
    win32::srwlock lock_;
    std::uint64_t damage_epoch_{};
    win32::event damage_event_;
};

} // namespace corehost::console
