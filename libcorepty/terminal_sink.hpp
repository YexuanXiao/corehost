#pragma once

#include "libconsole/console_output.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/console_shared_state.hpp"
#include "render_state.hpp"
#include "terminal_writer.hpp"
#include "utility/log.hpp"
#include "libvtstate/text.hpp"

#include "win32/event.hpp"
#include "win32/io.hpp"
#include "win32/thread.hpp"
#include "win32/overlapped_wait.hpp"
#include "win32/wait.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <atomic>
#include <mutex>
#include <span>
#include <string_view>

namespace corehost::conptyio
{

// ConPTY output sink. The kernel serializes a neutral console_output on its
// own thread into the existing terminal_writer buffer; a dedicated writer
// thread drains the resulting bytes to vt_out. Exactly one buffer is in flight
// at a time, so a slow terminal cannot grow memory.
class terminal_sink
{
  public:
    terminal_sink(terminal_writer &writer, console::console_context &context, console::console_shared_state &shared,
                  win32::event_view render_event, win32::event_view visibility_event,
                  const std::atomic<bool> &visible_state)
        : writer_{writer}, context_{context}, shared_{shared}, render_event_{render_event},
          visibility_event_{visibility_event}, visible_state_{visible_state},
          stop_event_{win32::create_tag, true, false}, closed_event_{win32::create_tag, true, false},
          is_overlapped_{win32::handle_is_async(writer.output())}
    {
        if (is_overlapped_)
        {
            io_event_ = win32::event{win32::create_tag, true, false};
            overlapped_.hEvent = io_event_.get();
        }
    }

    ~terminal_sink() noexcept
    {
        assert(!thread_.valid());
    }

    void start()
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = u"corehost-terminal-writer"}};
    }

    // Start one application output batch. Pending API-driven output is written
    // before the batch, then the output lock is retained so the whole batch is
    // composed into the existing writer buffer and written once at end.
    void begin_application_vt()
    {
        assert(!application_vt_batch_active_);
        std::unique_lock<win32::srwlock> output_lock{output_mutex_};
        writer_.buffer().clear();
        const auto bytes = compose(context_.take_output());
        if (!bytes.empty())
        {
            write_frame(bytes);
        }
        writer_.buffer().clear();
        application_vt_previous_cr_ = false;
        application_output_lock_ = std::move(output_lock);
        application_vt_batch_active_ = true;
    }

    // Append one raw application result (or the newly consumed part of a split
    // sequence) into the batch. The batch is written by end_application_vt.
    void append_application_vt(std::u16string_view sequence, bool understood, bool reset_shadow)
    {
        assert(application_vt_batch_active_);
        assert(application_output_lock_.owns_lock());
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
        assert(application_output_lock_.owns_lock());
        vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
        application_vt_previous_cr_ = false;
    }

    // Write the composed batch once, then absorb the whole local output delta.
    void end_application_vt()
    {
        assert(application_vt_batch_active_);
        assert(application_output_lock_.owns_lock());
        assert(!writer_.buffer().empty());
        write_frame(writer_.buffer().bytes());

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
        application_output_lock_.unlock();
        application_vt_batch_active_ = false;
    }

    void write_private_mode(console::private_mode mode, bool enabled)
    {
        assert(!application_vt_batch_active_);
        std::unique_lock<win32::srwlock> output_lock{output_mutex_};
        writer_.buffer().clear();
        vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
        write_frame(writer_.buffer().bytes());
    }

    void write_mouse_input_mode(bool enabled)
    {
        assert(!application_vt_batch_active_);
        std::unique_lock<win32::srwlock> output_lock{output_mutex_};
        writer_.buffer().clear();
        vtserializer::append_mouse_input_mode(writer_.buffer(), enabled);
        write_frame(writer_.buffer().bytes());
    }

    // Flush pending API-driven output before an application/API mode sequence
    // or raw VT. The caller holds the console lock, so the writer thread cannot
    // compose a newer frame; the output lock waits for any in-flight frame.
    void flush_pending_output()
    {
        assert(!application_vt_batch_active_);
        std::unique_lock<win32::srwlock> output_lock{output_mutex_};
        writer_.buffer().clear();
        const auto bytes = compose(context_.take_output());
        if (!bytes.empty())
        {
            write_frame(bytes);
        }
    }
    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    // 只生成字节，不碰写线程的槽位：必须在持有 kernel_.lock() 时调用。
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

    void stop_and_join()
    {
        assert(thread_.valid());
        stop_event_.set();
        thread_.join();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<terminal_sink *>(self)->run();
        return 0;
    }

    void run()
    {
        for (;;)
        {
            const auto wait = win32::wait_any(render_event_, stop_event_, visibility_event_, INFINITE);
            assert(wait.signaled());
            if (wait.index == 1)
            {
                break;
            }
            if (wait.index == 2)
            {
                const bool visible = visible_state_.load(std::memory_order_relaxed);
                std::unique_lock<win32::srwlock> output_lock;
                std::span<const char8_t> bytes;
                {
                    std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                    output_lock = std::unique_lock<win32::srwlock>{output_mutex_};
                    writer_.buffer().clear();
                    vtserializer::append_window_visibility(writer_.buffer(), visible);
                    bytes = writer_.buffer().bytes();
                }
                assert(!bytes.empty());
                write_frame(bytes);
                continue;
            }
            assert(wait.index == 0);

            std::span<const char8_t> bytes;
            std::unique_lock<win32::srwlock> output_lock;
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                bytes = compose(context_.take_output());
                if (!bytes.empty())
                {
                    output_lock = std::unique_lock<win32::srwlock>{output_mutex_};
                }
            }
            if (bytes.empty())
            {
                continue;
            }
            write_frame(bytes);
        }

        std::span<const char8_t> bytes;
        std::unique_lock<win32::srwlock> output_lock;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            bytes = compose(context_.take_output());
            if (!bytes.empty())
            {
                output_lock = std::unique_lock<win32::srwlock>{output_mutex_};
            }
        }
        if (!bytes.empty())
        {
            write_frame(bytes);
        }
    }

    void write_frame(std::span<const char8_t> bytes)
    {
        if (is_overlapped_)
        {
            write_overlapped(bytes);
            return;
        }
        write_synchronous(bytes);
    }

    void write_synchronous(std::span<const char8_t> bytes)
    {
        const auto result = win32::write_all(writer_.output(), bytes);
        writer_.buffer().clear();
        if (result.closed() || result.failed())
        {
            closed_event_.set();
        }
    }

    void write_overlapped(std::span<const char8_t> bytes)
    {
        std::size_t offset = 0;
        while (offset < bytes.size())
        {
            io_event_.reset();
            overlapped_ = {};
            overlapped_.hEvent = io_event_.get();

            DWORD written = 0;
            if (::WriteFile(writer_.output().get(), bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset),
                            &written, &overlapped_) == FALSE)
            {
                const auto error = ::GetLastError();
                if (error == ERROR_IO_PENDING)
                {
                    if (win32::wait_overlapped_or_stop(writer_.output(), io_event_.view(), stop_event_.view(),
                                                       overlapped_) == win32::overlapped_status::stopped)
                    {
                        writer_.buffer().clear();
                        return;
                    }
                    if (::GetOverlappedResult(writer_.output().get(), &overlapped_, &written, FALSE) == FALSE)
                    {
                        const auto result_error = ::GetLastError();
                        if (result_error == ERROR_OPERATION_ABORTED)
                        {
                            writer_.buffer().clear();
                            return;
                        }
                        if (win32::is_pipe_closed_error(static_cast<win32::error>(result_error)))
                        {
                            writer_.buffer().clear();
                            closed_event_.set();
                            return;
                        }
                        writer_.buffer().clear();
                        return;
                    }
                }
                else if (win32::is_pipe_closed_error(static_cast<win32::error>(error)))
                {
                    writer_.buffer().clear();
                    closed_event_.set();
                    return;
                }
                else
                {
                    writer_.buffer().clear();
                    return;
                }
            }
            offset += written;
        }
        writer_.buffer().clear();
        return;
    }

    terminal_writer &writer_;
    console::console_context &context_;
    console::console_shared_state &shared_;
    win32::event_view render_event_;
    win32::event_view visibility_event_;
    const std::atomic<bool> &visible_state_;
    win32::event stop_event_;
    win32::event closed_event_;
    bool is_overlapped_{};
    win32::event io_event_;
    OVERLAPPED overlapped_{};
    win32::srwlock output_mutex_;
    vtstate::terminal_progress progress_;
    bool shadow_unknown_{};
    bool application_vt_previous_cr_{};
    bool application_vt_batch_active_{};
    std::unique_lock<win32::srwlock> application_output_lock_;
    win32::basic_thread thread_;
};

} // namespace corehost::conptyio
