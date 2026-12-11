#pragma once

#include "libinterop/cell_geometry.hpp"

#include "libvtparser/vt_parser.hpp"

#include "deque.hpp"
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <algorithm>
#include <cstddef>
#include <Windows.h>

#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>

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
    interop::cell_extent size{};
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
    std::uint32_t control_state{};
    std::uint16_t scan_code{};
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

// 输入缓冲区（S）：事件存储与派生计数，不碰任何事件对象。
// Batch-oriented：read() 一次拷贝一段并从头部弹出；intrusive deque 让 push_front 为 O(1)。
class input_state
{
  public:
    static constexpr std::size_t max_events = 4096;

    [[nodiscard]] bool full() const noexcept
    {
        return events_.size() >= max_events;
    }

    // 还有待读取的记录（含尚未输出的 text pending 键）。
    [[nodiscard]] bool has_records() const noexcept
    {
        return !events_.empty() || text_up_pending_;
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

    // 鼠标按键状态（S）：跨消息累积，由输入解析读写。
    [[nodiscard]] std::uint32_t mouse_buttons() const noexcept
    {
        return mouse_button_state_;
    }

    void set_mouse_buttons(std::uint32_t buttons) noexcept
    {
        mouse_button_state_ = buttons;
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

  private:
    // 缓冲区变更只允许 input_channel 调用：入队/出队必须与 ready/space 事件
    // 成对发生，直接操作 input_state 会漏掉唤醒（见 3.4）。
    friend class input_channel;

    void push(input_event &&event)
    {
        account(event);
        events_.push_back(std::move(event));
    }

    void push_front(input_event &&event)
    {
        account(event);
        events_.push_front(std::move(event));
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
        return count;
    }

    void clear() noexcept
    {
        events_.clear();
        key_count_ = 0;
        text_up_pending_ = false;
    }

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
    std::size_t key_count_{};
    bool text_up_pending_{};
    char16_t text_up_char_{};
    std::uint32_t mouse_button_state_{};
};

// 输入通道（I）：ready/space 事件 + 对输入状态的引用。
// 所有入队/出队都经这里，保证缓冲区与唤醒事件成对更新：
//   push 之后置位 ready；读空之后复位 ready；clear 之后复位 ready；
//   每次读取后置位 space（背压）。
class input_channel
{
  public:
    explicit input_channel(input_state &state, win32::event_view ready_event) noexcept
        : state_{state}, ready_event_{ready_event}
    {
    }

    // 可选背压：space_event 为空表示不需要（ConPTY / defterm 不等待队列空间）。
    input_channel(input_state &state, win32::event_view ready_event, win32::event_view space_event) noexcept
        : state_{state}, ready_event_{ready_event}, space_event_{space_event}
    {
    }

    [[nodiscard]] bool full() const noexcept
    {
        return state_.full();
    }

    [[nodiscard]] bool empty() const noexcept
    {
        return state_.empty();
    }

    [[nodiscard]] bool has_key() const noexcept
    {
        return state_.has_key();
    }

    [[nodiscard]] std::uint32_t mouse_buttons() const noexcept
    {
        return state_.mouse_buttons();
    }

    void set_mouse_buttons(std::uint32_t buttons) noexcept
    {
        state_.set_mouse_buttons(buttons);
    }

    [[nodiscard]] bool has_records() const noexcept
    {
        return state_.has_records();
    }

    [[nodiscard]] std::size_t record_count() const noexcept
    {
        return state_.record_count();
    }

    [[nodiscard]] std::size_t peek(std::span<input_event> destination) const noexcept
    {
        return state_.peek(destination);
    }

    void push(input_event &&event)
    {
        state_.push(std::move(event));
        signal_ready();
    }

    void push_front(input_event &&event)
    {
        state_.push_front(std::move(event));
        signal_ready();
    }

    std::size_t read_raw(std::span<input_event> destination) noexcept
    {
        const auto count = state_.read_raw(destination);
        complete_read();
        return count;
    }

    std::size_t read(std::span<input_event> destination) noexcept
    {
        const auto count = state_.read(destination);
        complete_read();
        return count;
    }

    void clear() noexcept
    {
        state_.clear();
        reset_ready();
    }

  private:
    // 非拥有视图：事件对象由创建它的入口持有，生命周期必须覆盖本通道。
    void signal_ready() noexcept
    {
        if (ready_event_.valid())
        {
            ready_event_.set();
        }
    }

    // ready 表达"队列非空"这个电平：只有读空时才复位，否则等待方会丢失唤醒。
    void reset_ready() noexcept
    {
        if (ready_event_.valid())
        {
            ready_event_.reset();
        }
    }

    void complete_read() noexcept
    {
        if (!state_.has_records())
        {
            reset_ready();
        }
        if (space_event_.valid())
        {
            space_event_.set();
        }
    }

    input_state &state_;
    win32::event_view ready_event_{};
    win32::event_view space_event_{};
};

} // namespace corehost::consoleinput
