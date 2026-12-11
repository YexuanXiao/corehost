#pragma once

#include "signal.hpp"
#include "signal_thread.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>

namespace corehost::conptyio
{

// ConPTY signal source. The existing pty_signal_thread owns the pipe reader;
// this source exposes one exact, protocol-sized message slot and lets the
// consumer apply resize/clear/control outside the reader thread.
template <typename Sink>
class pty_signal_source
{
  public:
    // 读线程持锁直写：信号直接交给 sink，不再经过 mailbox。
    // sink 必须在构造时给出：start() 之后回调随时可能发生。
    pty_signal_source(win32::handle_view pipe, Sink &sink)
        : stop_event_{win32::create_tag, true, false}, sink_{sink}, consumer_{*this}, reader_{pipe, consumer_}
    {
    }

    pty_signal_source(const pty_signal_source &) = delete;
    pty_signal_source &operator=(const pty_signal_source &) = delete;

    void start()
    {
        reader_.start();
    }

    void stop_and_join()
    {
        stop_event_.set();
        reader_.stop_and_join();
    }

  private:
    struct consumer
    {
        pty_signal_source &owner;

        void on_signal(std::uint16_t id, std::span<const std::byte> payload)
        {
            owner.on_signal(id, payload);
        }

        void on_signal_eof()
        {
            owner.on_signal_eof();
        }
    };

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return win32::wait_one(stop_event_, 0).signaled();
    }

    void on_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        if (stop_requested())
        {
            return;
        }

        assert(payload.size() == payload_size_for(id));
        if (payload.size() > 8)
        {
            return;
        }

        sink_.on_signal(id, payload);
    }

    void on_signal_eof()
    {
        if (stop_requested())
        {
            return;
        }

        sink_.on_signal_eof();
    }

    win32::event stop_event_;
    Sink &sink_;
    consumer consumer_;
    pty_signal_thread<consumer> reader_;
};

} // namespace corehost::conptyio
