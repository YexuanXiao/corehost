#pragma once

#include "libime/tsf_host.hpp"
#include "utility/raw_buffer.hpp"

#include "win32/handle.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include <cassert>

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

    // sink 必须在构造时给出：start() 之后 TSF 回调随时可能发生。
    explicit window_tsf_input(Sink &sink) noexcept : sink_{sink}
    {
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

    void shutdown() noexcept
    {
        host_.shutdown();
    }

    window_tsf_input(const window_tsf_input &) = delete;
    window_tsf_input &operator=(const window_tsf_input &) = delete;

    // Client-relative caret rectangle; tsf_host converts it to screen space
    // in GetTextExt.
    void set_caret_rect_client(RECT caret) noexcept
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
        sink_.on_tsf_event(kind, text);
    }

    tsf_host host_;
    Sink &sink_;
    win32::srwlock caret_lock_;
    RECT caret_{};
};

} // namespace corehost::window
