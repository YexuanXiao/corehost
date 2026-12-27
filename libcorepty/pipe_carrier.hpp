#pragma once

// ConPTY 载体（L4）：把中立的 console_output 序列化成 VT 字节并写到 vt_out。
//
// 状态变更线程持 console lock 生成字节，按序交给 terminal_sink。默认由输出
// worker 在锁外提交管道，终端过慢时不会阻塞输入处理；显式选择同步模式时仍
// 保留 front/back 两代缓冲和一个 overlapped 写。
// 载体建立（P7b）时的初始输出也归这里，而不是 app 的构造体。

#include "libconsole/console_output.hpp"
#include "libconsole/console_context.hpp"
#include "terminal_sink.hpp"
#include "terminal_writer.hpp"
#include "utility/raw_buffer.hpp"
#include "libvtstate/control.hpp"
#include "win32/handle.hpp"

#include <string_view>

namespace corehost::conpty
{

class pipe_carrier
{
  public:
    pipe_carrier(win32::handle_view vt_out, bool inherit_cursor, console::console_context &context,
                 bool async = true)
        : writer_{vt_out}, sink_{writer_, context, async}
    {
        // 清屏 + 归位 + Focus Event Mode + Win32 Input Mode；inherit_cursor 时请求一次光标位置。
        vtserializer::append_clear_screen(writer_.buffer());
        vtserializer::append_cup(writer_.buffer(), 0, 0);
        vtserializer::append_private_mode(writer_.buffer(), console::private_mode::focus_events, true);
        vtserializer::append_private_mode(writer_.buffer(), console::private_mode::win32_input, true);
        if (inherit_cursor)
        {
            vtserializer::append_request_cursor_position(writer_.buffer());
        }
        writer_.flush();
    }

    pipe_carrier(const pipe_carrier &) = delete;
    pipe_carrier &operator=(const pipe_carrier &) = delete;

    void write_window_visibility(bool visible)
    {
        sink_.write_window_visibility(visible);
    }

    // 控制台锁内调用：生成这一帧的字节，无变化时返回空。
    [[nodiscard]] std::span<const char8_t> compose(const console::console_output &output)
    {
        if (!console::output_changed(output))
        {
            return {};
        }
        return sink_.compose(output);
    }

    // 退出前同步写私有模式关闭序列（关闭 Win32 Input Mode / Focus Event Mode）。
    void write_private_mode(console::private_mode mode, bool enabled)
    {
        sink_.write_private_mode(mode, enabled);
    }

    void begin_application_vt()
    {
        sink_.begin_application_vt();
    }

    // 应用原始 VT 进入与生成帧相同的有序终端输出路径；本地应用结果已应用后
    // 追加到当前 batch，由 end_application_vt 一次性写出并吸收输出增量。
    void append_application_vt(std::u16string_view sequence, bool understood, bool reset_shadow)
    {
        sink_.append_application_vt(sequence, understood, reset_shadow);
    }

    void append_private_mode(console::private_mode mode, bool enabled)
    {
        sink_.append_private_mode(mode, enabled);
    }

    void end_application_vt()
    {
        sink_.end_application_vt();
    }

    void write_mouse_input_mode(bool enabled)
    {
        sink_.write_mouse_input_mode(enabled);
    }

    // 调用者持有 console lock。先输出此前的 API 屏幕变化，再发原始 VT/API 模式。
    void flush_pending_output()
    {
        sink_.flush_pending_output();
    }

    [[nodiscard]] win32::event_view closed_event() const noexcept
    {
        return sink_.closed_event();
    }

    void wait_enqueued_output()
    {
        sink_.wait_enqueued_output();
    }

    void stop_and_join()
    {
        sink_.stop_and_join();
    }

  private:
    conptyio::terminal_writer writer_;
    conptyio::terminal_sink sink_;
};

} // namespace corehost::conpty
