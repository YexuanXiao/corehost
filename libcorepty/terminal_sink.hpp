#pragma once

#include "libconsole/console_output.hpp"
#include "libconsole/console_context.hpp"
#include "libconsole/console_shared_state.hpp"
#include "render_state.hpp"
#include "terminal_writer.hpp"
#include "utility/log.hpp"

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

    void start()
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = u"corehost-terminal-writer"}};
    }
    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    // 只生成字节，不碰写线程的槽位：必须在持有 kernel_.lock() 时调用。
    [[nodiscard]] std::span<const char8_t> compose(const console::console_output &output)
    {
        writer_.buffer().clear();
        assert(writer_.buffer().empty());

        // 私有模式的转义必须先于本帧内容发出（宿主据此才肯回送 SGR 鼠标序列）。
        // 状态层只报告"可能变了"；这里拿当前位图与上次发给宿主的快照比较，
        // 只发最终值：同帧内来回翻转不会产生多余的转义。
        if (output.private_modes_changed)
        {
            const auto &current = output.state->private_modes;
            for (std::uint16_t mode = 0; mode < console::private_mode_set::capacity; ++mode)
            {
                const auto enabled = current.test(mode);
                if (enabled == last_private_modes_.test(mode))
                {
                    continue;
                }
                switch (mode)
                {
                case 1000:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1000", enabled);
                    break;
                case 1002:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1002", enabled);
                    break;
                case 1003:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1003", enabled);
                    break;
                case 1004:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1004", enabled);
                    break;
                case 1005:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1005", enabled);
                    break;
                case 1006:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1006", enabled);
                    break;
                case 1015:
                    vtserializer::append_private_mode(writer_.buffer(), u8"1015", enabled);
                    break;
                case 2004:
                    vtserializer::append_private_mode(writer_.buffer(), u8"2004", enabled);
                    break;
                case 9001:
                    vtserializer::append_private_mode(writer_.buffer(), u8"9001", enabled);
                    break;
                default:
                    break;
                }
            }
            last_private_modes_ = current;
        }
        // 标题变化用 OSC 0 通知宿主；与私有模式一样，变化由 console_output 带出。
        if (output.title_changed)
        {
            const auto &title = output.state->title;
            vtserializer::append_window_title(writer_.buffer(), std::u16string_view{title.data(), title.size()});
        }

        // 历史被清空时通知宿主丢弃它自己的滚动历史（窗口模式直接刷新视图）。
        if (output.scrollback_cleared)
        {
            vtserializer::append_erase_display(writer_.buffer(), 3);
        }

        if (output.window_visibility_changed)
        {
            vtserializer::append_window_visibility(writer_.buffer(), output.state->window_visible);
        }

        const auto snapshot = corepty::render_snapshot::from_flags(
            output.scroll_lines, output.alternate_changed, output.viewport_changed, output.damage,
            output.cursor_changed, output.cursor_attributes_changed);
        corepty::render_snapshot_frame(snapshot, *output.screen, *output.state, progress_, writer_.buffer());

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
                writer_.buffer().clear();
                vtserializer::append_window_visibility(writer_.buffer(), visible);
                write_frame(writer_.buffer().bytes());
                continue;
            }
            assert(wait.index == 0);

            std::span<const char8_t> bytes;
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                bytes = compose(context_.take_output());
            }
            if (bytes.empty())
            {
                continue;
            }
            write_frame(bytes);
        }

        std::span<const char8_t> bytes;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            bytes = compose(context_.take_output());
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
    vtstate::terminal_progress progress_;
    console::private_mode_set last_private_modes_;
    win32::basic_thread thread_;
};

} // namespace corehost::conptyio
