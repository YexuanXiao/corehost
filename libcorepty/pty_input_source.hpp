#pragma once

#include "utility/raw_buffer.hpp"
#include "utf8.hpp"
#include "vt_input_thread.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace corehost::conptyio
{

// ConPTY vt_in source. It owns the existing vt_input_thread and publishes
// decoded input batches through a one-slot mailbox. It does not touch console
// state, terminal_writer, or the old session.
template <typename Sink>
class pty_input_source
{
  public:
    struct batch
    {
        utility::raw_u16buffer text;
        bool eof{};
    };

    // 读线程持锁直写：解码出的批直接交给 sink，不再经过 mailbox。
    // sink 在 pty_input_source 的读线程上被调用，加锁由调用方负责。
    explicit pty_input_source(win32::handle_view vt_in)
        : stop_{win32::create_tag, true, false}, consumer_{this}, reader_{vt_in, consumer_}
    {
    }

    pty_input_source(const pty_input_source &) = delete;
    pty_input_source &operator=(const pty_input_source &) = delete;

    void set_sink(Sink &target) noexcept
    {
        sink_ = &target;
    }

    void start()
    {
        reader_.start();
    }

    void stop_and_join()
    {
        stop_.set();
        reader_.stop_and_join();
    }

  private:
    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    struct consumer
    {
        pty_input_source *owner;

        void on_input_bytes(std::span<const std::byte> bytes)
        {
            owner->on_input_bytes(bytes);
        }

        void on_input_eof()
        {
            owner->on_input_eof();
        }
    };

    void on_input_bytes(std::span<const std::byte> bytes)
    {
        if (stop_requested())
        {
            return;
        }

        decoder_.decode(std::span<const char8_t>{reinterpret_cast<const char8_t *>(bytes.data()), bytes.size()}, text_);
        if (text_.empty())
        {
            return;
        }

        if (sink_ != nullptr)
        {
            sink_->on_input_bytes(std::span<const char16_t>{text_.data(), text_.size()});
        }
        text_.clear();
    }

    void on_input_eof()
    {
        if (stop_requested())
        {
            return;
        }

        if (sink_ != nullptr)
        {
            sink_->on_input_eof();
        }
    }

    win32::event stop_;
    Sink *sink_{};
    consumer consumer_;
    vt_input_thread<consumer> reader_;
    vtparser::utf8_decoder decoder_;
    utility::raw_u16buffer text_;
};

} // namespace corehost::conptyio
