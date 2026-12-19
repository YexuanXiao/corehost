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

#include <array>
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
        // Initial state is the baseline; the first frame must only contain
        // transitions, not a resend of modes that were already enabled.
        for (std::size_t i = 0; i < forwarded_private_modes.size(); ++i)
        {
            last_private_modes_[i] = context_.state().private_mode_enabled(forwarded_private_modes[i]);
        }
    }

    void start()
    {
        assert(!thread_.valid());
        thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = u"corehost-terminal-writer"}};
    }

    // App-originated VT (query/unknown/mode sequences) must enter the same
    // ordered stream as generated frames. The caller normally holds the console
    // lock; this method waits for the previous frame and writes synchronously so
    // no second frame can be queued.
    void forward_application_vt(std::u16string_view sequence)
    {
        if (sequence.empty())
        {
            return;
        }
        std::lock_guard<std::mutex> output_lock{output_mutex_};
        writer_.buffer().clear();
        vtserializer::append_utf16(writer_.buffer(), sequence);
        write_frame(writer_.buffer().bytes());
    }

    void write_private_mode(std::u8string_view mode, bool enabled)
    {
        std::lock_guard<std::mutex> output_lock{output_mutex_};
        writer_.buffer().clear();
        vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
        write_frame(writer_.buffer().bytes());
    }
    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    // 只生成字节，不碰写线程的槽位：必须在持有 kernel_.lock() 时调用。
    [[nodiscard]] std::span<const char8_t> compose(const console::console_output &output)
    {
        writer_.buffer().clear();
        assert(writer_.buffer().empty());

        // 私有模式的转义必须先于本帧内容发出（宿主据此才肯回送 SGR 鼠标序列）。
        // 状态层只报告“可能变了”；这里拿当前值与上次发给宿主的快照比较，
        // 只发最终值：同帧内来回翻转不会产生多余的转义。
        if (output.private_modes_changed)
        {
            for (std::size_t i = 0; i < forwarded_private_modes.size(); ++i)
            {
                const auto enabled = output.state->private_mode_enabled(forwarded_private_modes[i]);
                if (enabled == last_private_modes_[i])
                {
                    continue;
                }
                vtserializer::append_private_mode(writer_.buffer(),
                                                  console::private_mode_number(forwarded_private_modes[i]), enabled);
                last_private_modes_[i] = enabled;
            }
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
                std::lock_guard<std::mutex> output_lock{output_mutex_};
                writer_.buffer().clear();
                vtserializer::append_window_visibility(writer_.buffer(), visible);
                write_frame(writer_.buffer().bytes());
                continue;
            }
            assert(wait.index == 0);

            std::span<const char8_t> bytes;
            std::unique_lock<std::mutex> output_lock;
            {
                std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
                bytes = compose(context_.take_output());
                if (!bytes.empty())
                {
                    output_lock = std::unique_lock<std::mutex>{output_mutex_};
                }
            }
            if (bytes.empty())
            {
                continue;
            }
            write_frame(bytes);
        }

        std::span<const char8_t> bytes;
        std::unique_lock<std::mutex> output_lock;
        {
            std::unique_lock<win32::srwlock> console_lock{shared_.lock()};
            bytes = compose(context_.take_output());
            if (!bytes.empty())
            {
                output_lock = std::unique_lock<std::mutex>{output_mutex_};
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
    std::mutex output_mutex_;
    vtstate::terminal_progress progress_;
    // 过渡期：仍在做最终状态同步。应用原始 VT 透传落地后，这份白名单和
    // last_private_modes_ 会整体移除。
    static constexpr std::array<console::private_mode, 9> forwarded_private_modes{
        console::private_mode::auto_wrap,
        console::private_mode::mouse_tracking_button,
        console::private_mode::mouse_tracking_button_event,
        console::private_mode::mouse_tracking_any,
        console::private_mode::focus_events,
        console::private_mode::mouse_encoding_utf8,
        console::private_mode::mouse_encoding_sgr,
        console::private_mode::bracketed_paste,
        console::private_mode::win32_input,
    };
    std::array<bool, forwarded_private_modes.size()> last_private_modes_{};
    win32::basic_thread thread_;
};

} // namespace corehost::conptyio
