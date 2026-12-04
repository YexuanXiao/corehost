#pragma once

#include "vt_parser.hpp"

#include "deque.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"

#include <algorithm>
#include <cstddef>
#include <Windows.h>

#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>

namespace win32
{
class event;
}

namespace corehost::consoleinput
{

enum class virtual_key : std::uint16_t
{
    up = 0x26,
    down = 0x28,
    left = 0x25,
    right = 0x27,
    home = 0x24,
    end = 0x23,
    insert = 0x2D,
    del = 0x2E,
    page_up = 0x21,
    page_down = 0x22,
    f1 = 0x70,
    f2 = 0x71,
    f3 = 0x72,
    f4 = 0x73,
    f5 = 0x74,
    f6 = 0x75,
    f7 = 0x76,
    f8 = 0x77,
    f9 = 0x78,
    f10 = 0x79,
    f11 = 0x7A,
    f12 = 0x7B,
};

struct mouse_event
{
    std::int32_t x{};
    std::int32_t y{};
    std::uint32_t button_state{};
    std::uint32_t control_state{};
    std::uint32_t event_flags{};
};

struct window_event
{
    std::int16_t width{};
    std::int16_t height{};
};

// FOCUS_EVENT 的载荷只有一个方向位。
struct focus_event
{
    bool focused{};
};

struct key_event
{
    char16_t character{};
    virtual_key key{};
    std::uint16_t scan_code{};
    std::uint32_t control_state{};
    std::uint16_t repeat_count{1};
    bool key_down{true};
};

[[nodiscard]] inline key_event key_from_character(char16_t character, bool key_down = true) noexcept
{
    key_event event;
    event.character = character;
    event.key_down = key_down;
    if (character != 0)
    {
        const auto scan = ::VkKeyScanW(static_cast<wchar_t>(character));
        if (scan != -1)
        {
            event.key = static_cast<virtual_key>(LOBYTE(scan));
            const auto shift = HIBYTE(scan);
            event.control_state = (shift & 1) != 0 ? 0x0010 : 0;
            event.control_state |= (shift & 2) != 0 ? 0x0008 : 0;
            event.control_state |= (shift & 4) != 0 ? 0x0004 : 0;
            event.scan_code = static_cast<std::uint16_t>(::MapVirtualKeyW(LOBYTE(scan), MAPVK_VK_TO_VSC));
        }
    }
    return event;
}

// Text from a terminal is not a keyboard event. Keep the character but do not
// invent a virtual key, scan code, or modifier state for it.
[[nodiscard]] inline key_event key_from_text_character(char16_t character, bool key_down = true) noexcept
{
    key_event event;
    event.character = character;
    event.key_down = key_down;
    return event;
}

enum class input_event_type : std::uint8_t
{
    key,
    mouse,
    window,
    text,
    focus,
};

struct input_event
{
    // 事件的"种类"只有一个来源：variant 的活跃分支。这里不另存 type 字段，
    // 因为那会产生两份状态，一旦不同步就是 bug（例如改了 type 却没换 payload）。
    //
    // 读仍然写成 event.type、event.key()、event.text() ...；type() 由活跃分支
    // 推导，与 payload 永远一致。
    using input_payload = std::variant<key_event, mouse_event, window_event, utility::raw_u16string, focus_event>;

    input_payload payload{std::in_place_index<0>, key_event{}};
    // A text event batches one parser text run. Consumers that need per-key
    // semantics expand it at their boundary; the raw reader consumes it as a
    // batch.
    std::size_t text_offset{};

    input_event() = default;

    explicit input_event(key_event value) noexcept : payload{std::in_place_index<0>, value}
    {
    }

    explicit input_event(mouse_event value) noexcept : payload{std::in_place_index<1>, value}
    {
    }

    explicit input_event(window_event value) noexcept : payload{std::in_place_index<2>, value}
    {
    }

    explicit input_event(utility::raw_u16string value) noexcept : payload{std::in_place_index<3>, std::move(value)}
    {
    }

    explicit input_event(focus_event value) noexcept : payload{std::in_place_index<4>, value}
    {
    }

    // 种类只读：由活跃分支推导。
    [[nodiscard]] input_event_type type() const noexcept
    {
        switch (payload.index())
        {
        case 0:
            return input_event_type::key;
        case 1:
            return input_event_type::mouse;
        case 2:
            return input_event_type::window;
        case 3:
            return input_event_type::text;
        default:
            return input_event_type::focus;
        }
    }

    // 切换种类：同时换掉分支，不存在"type 改了 payload 没改"的中间态。
    void reset(input_event_type kind)
    {
        switch (kind)
        {
        case input_event_type::key:
            payload.emplace<0>(key_event{});
            break;
        case input_event_type::mouse:
            payload.emplace<1>(mouse_event{});
            break;
        case input_event_type::window:
            payload.emplace<2>(window_event{});
            break;
        case input_event_type::text:
            payload.emplace<3>(utility::raw_u16string{});
            break;
        case input_event_type::focus:
            payload.emplace<4>(focus_event{});
            break;
        }
    }

    [[nodiscard]] bool is(input_event_type kind) const noexcept
    {
        return type() == kind;
    }

    // 访问器不抛异常：分支不符时断言失败（Debug 暴露调用方读错类型），
    // Release 下仍返回该分支的存储，不产生 std::terminate。
    template <std::size_t I>
    [[nodiscard]] std::variant_alternative_t<I, input_payload> &at() noexcept
    {
        assert(payload.index() == I);
        return *std::get_if<I>(&payload);
    }
    template <std::size_t I>
    [[nodiscard]] const std::variant_alternative_t<I, input_payload> &at() const noexcept
    {
        assert(payload.index() == I);
        return *std::get_if<I>(&payload);
    }

    [[nodiscard]] key_event &key() noexcept
    {
        return at<0>();
    }
    [[nodiscard]] const key_event &key() const noexcept
    {
        return at<0>();
    }
    [[nodiscard]] mouse_event &mouse() noexcept
    {
        return at<1>();
    }
    [[nodiscard]] const mouse_event &mouse() const noexcept
    {
        return at<1>();
    }
    [[nodiscard]] window_event &window() noexcept
    {
        return at<2>();
    }
    [[nodiscard]] const window_event &window() const noexcept
    {
        return at<2>();
    }
    [[nodiscard]] utility::raw_u16string &text() noexcept
    {
        return at<3>();
    }
    [[nodiscard]] const utility::raw_u16string &text() const noexcept
    {
        return at<3>();
    }
    [[nodiscard]] focus_event &focus() noexcept
    {
        return at<4>();
    }
    [[nodiscard]] const focus_event &focus() const noexcept
    {
        return at<4>();
    }
};

// Converts parser keyboard messages to a portable key event. Non-keyboard
// messages return std::nullopt.
[[nodiscard]] std::optional<key_event> key_from_message(vtparser::vt_message_id id,
                                                        const vtparser::vt_message &message) noexcept;

[[nodiscard]] std::optional<mouse_event> mouse_from_message(vtparser::vt_message_id id,
                                                            const vtparser::vt_message &message,
                                                            std::uint32_t *current_buttons = nullptr) noexcept;

// Batch-oriented input queue. read() copies a whole span and pops from the
// front; an intrusive deque avoids vector front-erase and keeps push_front O(1).
class input_queue
{
  public:
    static constexpr std::size_t max_events = 4096;

    // 唤醒事件由入口登记，队列只保存非拥有视图；生命周期必须覆盖本队列。
    explicit input_queue(win32::handle_view ready_event) noexcept : ready_event_{ready_event}
    {
    }

    // 可选背压：space_event 为空表示不需要（ConPTY / defterm 不等待队列空间）。
    input_queue(win32::handle_view ready_event, win32::handle_view space_event) noexcept
        : ready_event_{ready_event}, space_event_{space_event}
    {
    }

    [[nodiscard]] bool full() const noexcept
    {
        return events_.size() >= max_events;
    }

    // 非拥有视图：事件对象由创建它的入口持有，生命周期必须覆盖本队列。
    void signal_ready() noexcept
    {
        if (ready_event_.valid())
        {
            ::SetEvent(ready_event_.get());
        }
    }

    // ready 事件表达"队列非空"这个电平：队列变空时必须复位。
    // ReinitializeInputBuffer 里也复位（:336 / :285）。
    void reset_ready() noexcept
    {
        if (ready_event_.valid())
        {
            ::ResetEvent(ready_event_.get());
        }
    }

    void push(input_event &&event)
    {
        account(event);
        events_.push_back(std::move(event));
        signal_ready();
    }

    void push_front(input_event &&event)
    {
        account(event);
        events_.push_front(std::move(event));
        signal_ready();
    }

    [[nodiscard]] std::size_t record_count() const noexcept
    {
        std::size_t count = text_up_pending_ ? 1 : 0;
        for (const auto &event : events_)
            count += event.type() == input_event_type::text ? text_record_count(event) : 1;
        return count;
    }

    [[nodiscard]] bool empty() const noexcept
    {
        return events_.empty();
    }

    [[nodiscard]] bool has_key() const noexcept
    {
        return key_count_ != 0;
    }

    std::size_t peek(std::span<input_event> destination) const noexcept
    {
        const auto destination_size = destination.size();
        std::size_t count = 0;
        if (text_up_pending_)
        {
            if (destination_size == 0)
                return 0;
            destination[count++] = make_text_key(text_up_char_, false);
        }
        for (const auto &event : events_)
        {
            if (count == destination_size)
                break;
            if (event.type() != input_event_type::text)
            {
                destination[count++] = event;
                continue;
            }
            auto offset = event.text_offset;
            bool pending = false;
            char16_t pending_character{};
            const auto before = count;
            count = append_text_event(event, offset, destination, count, pending, pending_character);
            if (count == before)
                break;
        }
        return count;
    }

    // Raw consumers need the text batch intact. Console consumers use read(),
    // which expands it at the queue boundary.
    std::size_t read_raw(std::span<input_event> destination) noexcept
    {
        const auto count = std::min(destination.size(), events_.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            auto &front = events_.front();
            unaccount(front);
            destination[i] = std::move(front);
            events_.pop_front();
        }
        // 队列被读空时复位 ready。
        // 队列被读空时复位 ready。
        {
            reset_ready();
        }
        if (space_event_.valid())
        {
            ::SetEvent(space_event_.get());
        }
        return count;
    }

    std::size_t read(std::span<input_event> destination) noexcept
    {
        const auto destination_size = destination.size();
        std::size_t count = 0;
        if (destination_size == 0)
            return 0;
        if (text_up_pending_)
        {
            destination[count++] = make_text_key(text_up_char_, false);
            text_up_pending_ = false;
        }
        while (count < destination_size && !events_.empty())
        {
            auto &front = events_.front();
            if (front.type() != input_event_type::text)
            {
                const bool key_down = front.type() == input_event_type::key && front.key().key_down;
                destination[count++] = std::move(front);
                if (key_down)
                    --key_count_;
                events_.pop_front();
                continue;
            }
            if (front.text_offset >= front.text().size())
            {
                events_.pop_front();
                continue;
            }
            const auto offset_before = front.text_offset;
            const auto count_before = count;
            count = append_text_event(front, front.text_offset, destination, count, text_up_pending_, text_up_char_);
            key_count_ -= front.text_offset - offset_before;
            if (count == count_before)
                break;
            if (front.text_offset >= front.text().size())
                events_.pop_front();
        }
        // 队列被读空时复位 ready。
        // 队列被读空时复位 ready。
        {
            reset_ready();
        }
        if (space_event_.valid())
        {
            ::SetEvent(space_event_.get());
        }
        return count;
    }

    void clear() noexcept
    {
        events_.clear();
        key_count_ = 0;
        text_up_pending_ = false;
        // 清空队列同样复位 ready。
        // 清空队列同样复位 ready。
    }

  private:
    [[nodiscard]] static std::size_t text_record_count(const input_event &event) noexcept
    {
        return (event.text().size() - event.text_offset) * 2;
    }

    [[nodiscard]] static bool complete_text_fits(const input_event &event, std::size_t used,
                                                 std::size_t capacity) noexcept
    {
        return used == 0 || text_record_count(event) <= capacity - used;
    }

    [[nodiscard]] static input_event make_text_key(char16_t character, bool key_down) noexcept
    {
        input_event event{};
        event.reset(input_event_type::key);
        event.key() = key_from_text_character(character, key_down);
        return event;
    }

    // Expands a text batch into down/up key records without splitting a batch
    // when the destination has already been partially filled.
    static std::size_t append_text_event(const input_event &event, std::size_t &offset,
                                         std::span<input_event> destination, std::size_t count, bool &up_pending,
                                         char16_t &up_character) noexcept
    {
        if (!complete_text_fits(event, count, destination.size()))
            return count;
        while (offset < event.text().size() && count < destination.size())
        {
            const auto character = event.text()[offset++];
            destination[count++] = make_text_key(character, true);
            if (count < destination.size())
            {
                destination[count++] = make_text_key(character, false);
            }
            else
            {
                up_pending = true;
                up_character = character;
            }
        }
        return count;
    }

    void account(const input_event &event) noexcept
    {
        if (event.type() == input_event_type::key && event.key().key_down)
            ++key_count_;
        else if (event.type() == input_event_type::text)
            key_count_ += event.text().size();
    }

    void unaccount(const input_event &event) noexcept
    {
        if (event.type() == input_event_type::key && event.key().key_down)
            --key_count_;
        else if (event.type() == input_event_type::text)
            key_count_ -= event.text().size() - event.text_offset;
    }

    bizwen::deque<input_event> events_;
    win32::handle_view space_event_{};
    win32::handle_view ready_event_{};
    std::size_t key_count_{};
    bool text_up_pending_{};
    char16_t text_up_char_{};
};

} // namespace corehost::consoleinput
