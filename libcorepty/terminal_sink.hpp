#pragma once

#include "libconsole/console_output.hpp"
#include "libconsole/console_context.hpp"
#include "render_state.hpp"
#include "terminal_writer.hpp"
#include "utility/log.hpp"
#include "libvtstate/text.hpp"

#include "win32/event.hpp"
#include "win32/io.hpp"
#include "win32/overlapped_wait.hpp"
#include "win32/srwlock.hpp"
#include "win32/thread.hpp"
#include "deque.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace corehost::conptyio
{

// ConPTY output sink. Output is composed under the console lock and submitted by
// an output worker by default, so pipe submission never blocks the console lock.
// Callers that need deterministic blocking can explicitly choose synchronous
// mode; it keeps the single front/back buffer model used by direct tests.
class terminal_sink
{
  public:
    terminal_sink(terminal_writer &writer, console::console_context &context, bool async = true)
        : writer_{writer}, context_{context}, stop_event_{win32::create_tag, true, false},
          closed_event_{win32::create_tag, true, false}, is_overlapped_{win32::handle_is_async(writer.output())},
          async_{async}
    {
        if (is_overlapped_)
        {
            io_event_ = win32::event{win32::create_tag, true, false};
            overlapped_.hEvent = io_event_.get();
        }
        if (async_)
        {
            thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = u"corehost-terminal-writer"}};
        }
    }

    ~terminal_sink() noexcept
    {
        stop_event_.set();
        if (async_)
        {
            stop_writer();
        }
        else
        {
            drain_pending();
        }
    }

    // Start one application output batch. Pending API-driven output is written
    // before the batch, then the output lock is retained so the whole batch is
    // composed into the current back buffer and submitted once at end.
    void begin_application_vt()
    {
        assert(!application_vt_batch_active_);
        writer_.buffer().clear();
        (void)compose(context_.take_output());
        write_frame();
        writer_.buffer().clear();
        application_vt_previous_cr_ = false;
        application_vt_batch_active_ = true;
    }

    // Append one raw application result (or the newly consumed part of a split
    // sequence) into the batch. The batch is written by end_application_vt.
    void append_application_vt(std::u16string_view sequence, bool understood, bool reset_shadow)
    {
        assert(application_vt_batch_active_);
        if (!sequence.empty())
        {
            if (context_.state().disable_newline_auto_return())
            {
                vtserializer::append_utf16(writer_.buffer(), sequence);
            }
            else
            {
                vtserializer::append_utf16_translate_crlf(writer_.buffer(), sequence, application_vt_previous_cr_);
            }
        }
        if (reset_shadow)
        {
            assert(understood);
            shadow_unknown_ = false;
        }
        if (!understood)
        {
            shadow_unknown_ = true;
        }
    }

    // Append a mode reassertion produced by the current application transaction.
    void append_private_mode(console::private_mode mode, bool enabled)
    {
        assert(application_vt_batch_active_);
        vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
        application_vt_previous_cr_ = false;
    }

    // Write the composed batch once, then absorb the whole local output delta.
    void end_application_vt()
    {
        assert(application_vt_batch_active_);
        assert(!writer_.buffer().empty());
        write_frame();

        auto output = context_.take_output();
        output.screen.clear_damage();
        if (shadow_unknown_)
        {
            progress_.invalidate();
        }
        else
        {
            corepty::note_terminal_cursor(progress_, output.screen, output.screen.cursor_position());
        }
        application_vt_batch_active_ = false;
    }

    void write_private_mode(console::private_mode mode, bool enabled)
    {
        assert(!application_vt_batch_active_);
        writer_.buffer().clear();
        vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
        write_frame();
    }

    void write_mouse_input_mode(bool enabled)
    {
        assert(!application_vt_batch_active_);
        writer_.buffer().clear();
        vtserializer::append_mouse_input_mode(writer_.buffer(), enabled);
        write_frame();
    }

    void write_window_visibility(bool visible)
    {
        assert(!application_vt_batch_active_);
        writer_.buffer().clear();
        vtserializer::append_window_visibility(writer_.buffer(), visible);
        write_frame();
    }

    // Flush pending API-driven output before an application/API mode sequence
    // or raw VT. The caller holds the console lock.
    void flush_pending_output()
    {
        assert(!application_vt_batch_active_);
        writer_.buffer().clear();
        (void)compose(context_.take_output());
        write_frame();
    }

    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    // 只生成字节，不碰写入状态：必须在持有 console lock 时调用。
    [[nodiscard]] std::span<const char8_t> compose(const console::console_output &output)
    {
        writer_.buffer().clear();
        assert(writer_.buffer().empty());

        // 标题变化用 OSC 0 通知宿主；当前帧由 console_output 带出。
        if (output.title_changed)
        {
            const auto &title = output.state.title;
            vtserializer::append_window_title(writer_.buffer(), std::u16string_view{title.data(), title.size()});
        }

        // 历史被清空时通知宿主丢弃它自己的滚动历史（窗口模式直接刷新视图）。
        if (output.scrollback_cleared)
        {
            vtserializer::append_erase_display(writer_.buffer(), 3);
        }

        if (output.window_visibility_changed)
        {
            vtserializer::append_window_visibility(writer_.buffer(), output.state.window_visible);
        }

        const auto snapshot =
            corepty::render_snapshot::from_flags(output.scroll_lines, output.alternate_changed, output.viewport_changed,
                                                 output.damage, output.cursor_changed);
        if (shadow_unknown_ && snapshot.kind() != corepty::render_frame_kind::none)
        {
            const auto cursor = output.screen.cursor_position();
            vtserializer::render_viewport(writer_.buffer(), output.screen, cursor, output.state, false, true, true);
            output.screen.clear_damage();
            corepty::note_terminal_cursor(progress_, output.screen, cursor);
            shadow_unknown_ = false;
        }
        else
        {
            corepty::render_snapshot_frame(snapshot, output.screen, output.state, progress_, writer_.buffer());
        }

        return writer_.buffer().bytes();
    }

    [[nodiscard]] win32::event_view closed_event() const noexcept
    {
        return closed_event_.view();
    }

    void wait_enqueued_output()
    {
        if (!async_)
        {
            return;
        }
        std::unique_lock<win32::srwlock> lock{queue_mutex_};
        const auto target = enqueued_frames_;
        while (completed_frames_ < target)
        {
            queue_condition_.wait(lock);
        }
    }

    void stop_and_join() noexcept
    {
        stop_event_.set();
        if (async_)
        {
            stop_writer();
        }
        else
        {
            drain_pending();
        }
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<terminal_sink *>(self)->run_writer();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return win32::wait_one(stop_event_.view(), 0).signaled();
    }

    void enqueue_frame()
    {
        if (writer_.buffer().empty())
        {
            return;
        }
        vtserializer::byte_buffer frame;
        frame.swap(writer_.buffer());
        {
            std::unique_lock<win32::srwlock> lock{queue_mutex_};
            queued_frames_.emplace_back();
            queued_frames_.back().swap(frame);
            ++enqueued_frames_;
            if (!free_frames_.empty())
            {
                writer_.buffer().swap(free_frames_.back());
                free_frames_.pop_back();
            }
        }
        queue_event_.set();
    }

    void recycle_frame(vtserializer::byte_buffer &frame) noexcept
    {
        frame.clear();
        std::unique_lock<win32::srwlock> lock{queue_mutex_};
        free_frames_.emplace_back();
        free_frames_.back().swap(frame);
        ++completed_frames_;
        queue_condition_.notify_all();
    }

    void run_writer()
    {
        for (;;)
        {
            const auto wait = win32::wait_any(queue_event_.view(), stop_event_.view(), INFINITE);
            assert(wait.signaled());
            if (wait.index == 1)
            {
                break;
            }
            for (;;)
            {
                if (stop_requested())
                {
                    break;
                }
                vtserializer::byte_buffer frame;
                {
                    std::unique_lock<win32::srwlock> lock{queue_mutex_};
                    if (queued_frames_.empty())
                    {
                        break;
                    }
                    frame.swap(queued_frames_.front());
                    queued_frames_.pop_front();
                }
                if (!frame.empty())
                {
                    write_queued_frame(frame);
                    recycle_frame(frame);
                }
            }
            if (stop_requested())
            {
                break;
            }
        }
        std::unique_lock<win32::srwlock> lock{queue_mutex_};
        queued_frames_.clear();
        free_frames_.clear();
        completed_frames_ = enqueued_frames_;
        queue_condition_.notify_all();
    }

    void write_queued_frame(vtserializer::byte_buffer &frame)
    {
        if (!is_overlapped_)
        {
            write_synchronous(frame.bytes());
            return;
        }
        if (stop_requested())
        {
            return;
        }
        front_.swap(frame);
        front_offset_ = 0;
        write_front();
        drain_pending();
    }

    void stop_writer() noexcept
    {
        if (!thread_.valid())
        {
            return;
        }
        if (!is_overlapped_)
        {
            for (;;)
            {
                const auto wait = win32::wait_any(thread_.view(), write_in_progress_.view(), INFINITE);
                assert(wait.signaled());
                if (wait.index == 0)
                {
                    thread_.join();
                    return;
                }
                (void)::CancelSynchronousIo(thread_.get());
            }
        }
        thread_.join();
    }

    void write_frame()
    {
        if (async_)
        {
            enqueue_frame();
            return;
        }
        if (!is_overlapped_)
        {
            write_synchronous(writer_.buffer().bytes());
            writer_.buffer().clear();
            return;
        }

        drain_pending();
        if (writer_.buffer().empty())
        {
            return;
        }
        front_.swap(writer_.buffer());
        writer_.buffer().clear();
        front_offset_ = 0;
        write_front();
    }

    void write_synchronous(std::span<const char8_t> bytes)
    {
        write_in_progress_.set();
        const auto result = win32::write_all(writer_.output(), bytes);
        write_in_progress_.reset();
        if (result.closed() || result.failed())
        {
            closed_event_.set();
        }
    }

    void drain_pending()
    {
        while (pending_)
        {
            const auto wait =
                win32::wait_overlapped_or_stop(writer_.output(), io_event_.view(), stop_event_.view(), overlapped_);
            if (wait == win32::overlapped_status::stopped)
            {
                pending_ = false;
                front_.clear();
                front_offset_ = 0;
                return;
            }

            DWORD written = 0;
            if (::GetOverlappedResult(writer_.output().get(), &overlapped_, &written, FALSE) == FALSE)
            {
                const auto error = ::GetLastError();
                pending_ = false;
                front_.clear();
                front_offset_ = 0;
                if (win32::is_pipe_closed_error(static_cast<win32::error>(error)))
                {
                    closed_event_.set();
                }
                return;
            }

            pending_ = false;
            front_offset_ += written;

            if (front_offset_ < front_.size())
            {
                write_front();
            }
            else
            {
                front_.clear();
                front_offset_ = 0;
            }
        }
    }

    void write_front()
    {
        while (front_offset_ < front_.size())
        {
            io_event_.reset();
            overlapped_ = {};
            overlapped_.hEvent = io_event_.get();

            const auto remaining = front_.size() - front_offset_;
            const auto chunk = std::min<std::size_t>(remaining, MAXDWORD);
            DWORD written = 0;
            const auto *data = front_.bytes().data() + front_offset_;
            if (::WriteFile(writer_.output().get(), data, static_cast<DWORD>(chunk), &written, &overlapped_) == FALSE)
            {
                const auto error = ::GetLastError();
                if (error == ERROR_IO_PENDING)
                {
                    pending_ = true;
                    return;
                }
                front_.clear();
                front_offset_ = 0;
                if (win32::is_pipe_closed_error(static_cast<win32::error>(error)))
                {
                    closed_event_.set();
                }
                return;
            }

            if (written == 0)
            {
                front_.clear();
                front_offset_ = 0;
                return;
            }
            front_offset_ += written;
        }

        front_.clear();
        front_offset_ = 0;
    }

    terminal_writer &writer_;
    console::console_context &context_;
    win32::event stop_event_;
    win32::event closed_event_;
    bool is_overlapped_{};
    bool async_{};
    win32::event io_event_;
    win32::event queue_event_{win32::create_tag, false, false};
    win32::event write_in_progress_{win32::create_tag, true, false};
    OVERLAPPED overlapped_{};
    win32::srwlock queue_mutex_;
    win32::condition_variable queue_condition_;
    bizwen::deque<vtserializer::byte_buffer> queued_frames_;
    std::vector<vtserializer::byte_buffer> free_frames_;
    std::uint64_t enqueued_frames_{};
    std::uint64_t completed_frames_{};
    win32::basic_thread thread_;
    vtstate::terminal_progress progress_;
    bool shadow_unknown_{};
    bool application_vt_previous_cr_{};
    bool application_vt_batch_active_{};
    vtserializer::byte_buffer front_;
    std::size_t front_offset_{};
    bool pending_{};
};

} // namespace corehost::conptyio
