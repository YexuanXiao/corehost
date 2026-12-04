#pragma once

#include "console_output.hpp"
#include "render_state.hpp"
#include "terminal_writer.hpp"
#include "utility/log.hpp"
#include "utility/raw_buffer.hpp"

#include "win32/event.hpp"
#include "win32/io.hpp"
#include "win32/thread.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <span>
#include <utility>
#include <vector>

namespace corehost::conptyio
{

// ConPTY output sink. The kernel serializes a neutral console_output on its
// own thread into the existing terminal_writer buffer; a dedicated writer
// thread drains the resulting bytes to vt_out. Exactly one batch is in flight
// at a time, so a slow terminal cannot grow memory.
class terminal_sink
{
  public:
    using batch = utility::raw_u8buffer;

    explicit terminal_sink(terminal_writer &writer)
        : writer_{writer}, stop_{win32::create_tag, true, false}, ready_{win32::create_tag, true, false},
          space_{win32::create_tag, true, false}, closed_{win32::create_tag, true, false}
    {
        thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = u"corehost-terminal-writer"}};
    }

    ~terminal_sink()
    {
        stop_and_join();
    }

    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    // 只生成字节，不碰写线程的槽位：必须在持有 kernel_.lock() 时调用。
    [[nodiscard]] batch compose(const console::console_output &output)
    {
        if (stop_requested())
        {
            return {};
        }

        // 私有模式的转义必须先于本帧内容发出（宿主据此才肯回送 SGR 鼠标序列）。
        for (const auto &[mode, enabled] : output.state->take_private_modes())
        {
            switch (mode)
            {
            case 1000:
            case 1002:
            case 1003:
            case 1004:
            case 1005:
            case 1006:
            case 1015:
            case 2004:
            case 9001:
                vtserializer::append_private_mode(writer_.buffer(), mode, enabled);
                break;
            default:
                break;
            }
        }

        const auto snapshot = corepty::render_snapshot::from_flags(
            output.scroll_lines, output.alternate_changed, output.viewport_changed, output.damage,
            output.cursor_changed, output.cursor_attributes_changed);
        corepty::render_snapshot_frame(snapshot, *output.screen, *output.state, writer_.buffer());

        batch bytes{writer_.buffer().bytes().begin(), writer_.buffer().bytes().end()};
        writer_.buffer().clear();
        return bytes;
    }

    // 锁外调用：这里可能阻塞等待写线程取走上一批。
    void submit(batch &&bytes)
    {
        if (bytes.empty())
        {
            return;
        }
        (void)push(std::move(bytes));
    }

    [[nodiscard]] win32::handle_view closed_event() const noexcept
    {
        return closed_.view();
    }

    void stop_and_join()
    {
        stop_.set();
        // start() 是 stop_and_join() 的前置条件：线程必然已经启动。
        assert(thread_.valid());
        thread_.join();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<terminal_sink *>(self)->run();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    // 单槽位入队：槽位空闲则放入并唤醒写线程，否则返回 false 由调用方等待。
    //
    // space_ 的复位放在锁内：写线程只要看到 pending_ 为真就会 space_.set()，
    // 复位若落在锁外，那次 set 可能被随后的 reset 吃掉，生产者再等就是永久阻塞。
    [[nodiscard]] bool try_push(batch &&value)
    {
        {
            std::unique_lock<win32::srwlock> lock{lock_};
            if (pending_)
            {
                return false;
            }
            space_.reset();
            batch_ = std::move(value);
            pending_ = true;
        }
        ready_.set();
        return true;
    }

    [[nodiscard]] bool push(batch &&value)
    {
        if (stop_requested())
        {
            return false;
        }

        for (;;)
        {
            if (try_push(std::move(value)))
            {
                return true;
            }

            const HANDLE waits[2] = {space_.get(), stop_.get()};
            const auto wait = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 1)
            {
                return false;
            }
            if (wait != WAIT_OBJECT_0)
            {
                win32::throw_last_error();
            }
        }
    }

    // 单槽位出队：取走则唤醒可再入队。ready_ 的复位同样在锁内：入队方一看到
    // pending_ 为假就会 ready_.set()，锁外复位会吃掉那次唤醒。
    [[nodiscard]] bool try_pop(batch &value)
    {
        {
            std::unique_lock<win32::srwlock> lock{lock_};
            if (!pending_)
            {
                return false;
            }
            value = std::move(batch_);
            pending_ = false;
            ready_.reset();
        }
        space_.set();
        return true;
    }

    void run()
    {
        for (;;)
        {
            batch bytes;
            if (!try_pop(bytes))
            {
                const HANDLE waits[2] = {ready_.get(), stop_.get()};
                const auto wait = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wait == WAIT_OBJECT_0 + 1)
                {
                    return;
                }
                if (wait != WAIT_OBJECT_0)
                {
                    win32::throw_last_error();
                }
                if (!try_pop(bytes))
                {
                    continue;
                }
            }

            if (!bytes.empty())
            {
                const auto result =
                    win32::write_all(writer_.output(), std::span<const char8_t>{bytes.data(), bytes.size()});
                if (result.closed())
                {
                    (void)::SetEvent(closed_.get());
                    return;
                }
                if (result.failed())
                {
                    LOG("terminal_sink: write failed error=%u", static_cast<unsigned>(result.error));
                    (void)::SetEvent(closed_.get());
                    return;
                }
            }
        }
    }

    terminal_writer &writer_;
    win32::event stop_;
    win32::event ready_;
    win32::event space_;
    win32::event closed_;
    win32::srwlock lock_;
    batch batch_;
    bool pending_{};
    win32::basic_thread thread_;
};

} // namespace corehost::conptyio
