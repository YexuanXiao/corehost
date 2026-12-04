#pragma once

#include "tsf_host.hpp"
#include "utility/raw_buffer.hpp"

#include "win32/handle.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace corehost::window
{

// TSF input adapter. It must be constructed and destroyed on the HWND thread
// because tsf_host/ITfThreadMgr are apartment-bound. The public surface is
// non-virtual; the ITf* sink implementation is the external COM requirement.
template <typename Sink>
class window_tsf_input
{
  public:
    struct event
    {
        enum class kind
        {
            composition,
            commit,
        };

        kind type{};
        utility::raw_u16buffer text;
    };

    window_tsf_input() noexcept = default;

    explicit window_tsf_input(HWND window, std::int32_t candidate_offset_cells = 2, bool enabled = true)
    {
        start(window, candidate_offset_cells, enabled);
    }

    void start(HWND window, std::int32_t candidate_offset_cells = 2, bool enabled = true) noexcept
    {
        host_.initialize(window,
                         tsf_host::callbacks{this, &window_tsf_input::on_commit, &window_tsf_input::on_composition,
                                             &window_tsf_input::on_caret, candidate_offset_cells, enabled});
    }

    [[nodiscard]] bool active() const noexcept
    {
        return host_.active();
    }

    [[nodiscard]] bool composition_active() const noexcept
    {
        return host_.composition_active();
    }

    void stop() noexcept
    {
        host_.shutdown();
    }

    window_tsf_input(const window_tsf_input &) = delete;
    window_tsf_input &operator=(const window_tsf_input &) = delete;

    // 接收者：TSF 回调与消费者在同一条 HWND 线程上，所以不需要队列、锁或事件。
    // 原来这里的 source_mailbox 只会把提交文本多绕一圈，并在槽位被占时丢弃。
    void set_sink(Sink &target) noexcept
    {
        sink_ = &target;
    }

    void set_caret_rect(RECT caret) noexcept
    {
        std::unique_lock<win32::srwlock> lock{caret_lock_};
        caret_ = caret;
    }

  private:
    static void on_commit(void *context, std::u16string_view text) noexcept
    {
        static_cast<window_tsf_input *>(context)->push(event::kind::commit, text);
    }

    static void on_composition(void *context, std::u16string_view text) noexcept
    {
        static_cast<window_tsf_input *>(context)->push(event::kind::composition, text);
    }

    static RECT on_caret(void *context) noexcept
    {
        auto *self = static_cast<window_tsf_input *>(context);
        std::unique_lock<win32::srwlock> lock{self->caret_lock_};
        return self->caret_;
    }

    void push(event::kind kind, std::u16string_view text)
    {
        if (sink_ != nullptr)
        {
            sink_->on_tsf_event(kind, text);
        }
    }

    tsf_host host_;
    Sink *sink_{};
    win32::srwlock caret_lock_;
    RECT caret_{};
};

} // namespace corehost::window
