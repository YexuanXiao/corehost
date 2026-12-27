#pragma once

#include "libconsole/console_context.hpp"
#include "libcoreio/condrv_io.hpp"
#include "libconsole/line_editor.hpp"
#include "utility/raw_buffer.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>

namespace corehost::consolehost
{

// Raw input engine: converts input events into the byte stream served by
// RAW_READ. When ENABLE_LINE_INPUT is on it also performs cooked line editing
// and echo (see cooked_event / redraw_line) before the CRLF is appended.
class console_raw_ingress
{
  public:
    explicit console_raw_ingress(console::console_context &context) noexcept : context_{context}
    {
    }

    console_raw_ingress(const console_raw_ingress &) = delete;
    console_raw_ingress &operator=(const console_raw_ingress &) = delete;

    [[nodiscard]] std::size_t read(std::span<char> output)
    {
        ingest();
        const auto available = raw_.size() - raw_offset_;
        const auto count = std::min(output.size(), available);
        if (count != 0)
        {
            std::memcpy(output.data(), raw_.data() + raw_offset_, count);
            raw_offset_ += count;
            if (raw_offset_ == raw_.size())
            {
                raw_.clear();
                raw_offset_ = 0;
            }
        }
        return count;
    }

    // Server RAW_READ entry. Returns true when the request completed inline;
    // false means the request is suspended and will be retried with the same
    // message by console_server_frame_pump.
    [[nodiscard]] bool handle_raw_read(coreio::io_msg &message)
    {
        std::size_t capacity = 0;
        (void)raw_output(message, capacity);
        if (capacity == 0)
        {
            coreio::prepare_completion(message, 0, 0, message.body, 0);
            return true;
        }

        return complete_read(message);
    }

    // Called by the frame pump when input or close arrives for a suspended RAW_READ.
    [[nodiscard]] bool complete_pending(coreio::io_msg &message)
    {
        return complete_read(message);
    }

    void terminate_pending(coreio::io_msg &message, LONG status) noexcept
    {
        if (owns_line(message))
        {
            reset_line_session();
        }
        coreio::prepare_completion(message, status, 0, nullptr, 0);
    }

    [[nodiscard]] bool line_input_mode() const noexcept
    {
        return context_.state().line_input();
    }

    [[nodiscard]] bool take_alerted() noexcept
    {
        const auto value = alerted_;
        alerted_ = false;
        return value;
    }

    [[nodiscard]] bool eof() const noexcept
    {
        return eof_ && raw_offset_ == raw_.size();
    }

  private:
    [[nodiscard]] BYTE *raw_output(coreio::io_msg &message, std::size_t &capacity)
    {
        const auto requested = static_cast<std::size_t>(message.descriptor.OutputSize);
        if (!message.output_external && requested <= sizeof(message.body))
        {
            capacity = requested;
            return message.body;
        }

        message.output_external = true;
        message.output_offset = 0;
        if (message.output_payload.size() < requested)
        {
            message.output_payload.resize(requested);
        }
        capacity = requested;
        return message.output_payload.data();
    }

    [[nodiscard]] bool complete_read(coreio::io_msg &message)
    {
        if (line_owner_active_ && !owns_line(message))
        {
            return false;
        }
        if (line_owner_active_ && !context_.state().line_input())
        {
            reset_line_session();
        }

        std::size_t capacity = 0;
        auto *output = raw_output(message, capacity);
        const auto written = read(std::span<char>{reinterpret_cast<char *>(output), capacity});
        if (written != 0)
        {
            release_line_owner(message);
            if (message.output_external)
            {
                coreio::prepare_completion(message, 0, written, nullptr, 0);
            }
            else
            {
                coreio::prepare_completion(message, 0, written, message.body, written);
            }
            return true;
        }

        if (take_alerted())
        {
            release_line_owner(message);
            coreio::prepare_completion(message, coreio::error::status_alerted, 0, nullptr, 0);
            return true;
        }

        if (eof())
        {
            eof_ = false;
            release_line_owner(message);
            coreio::prepare_completion(message, 0, 0, nullptr, 0);
            return true;
        }

        if (line_input_mode())
        {
            if (!line_owner_active_)
            {
                set_line_owner(message);
            }
        }
        else
        {
            release_line_owner(message);
        }
        return false;
    }

    void append_input_text(std::u16string_view text)
    {
        if (text.empty())
        {
            return;
        }
        assert(text.size() <= std::numeric_limits<int>::max());

        const auto code_page = context_.state().input_code_page;
        const auto capacity = utility::narrow_capacity_from_wide(text.size(), code_page == CP_UTF8);
        compact_raw();
        const auto offset = raw_.size();
        raw_.resize(offset + capacity);
        const auto converted = ::WideCharToMultiByte(
            code_page, 0, reinterpret_cast<const wchar_t *>(text.data()), static_cast<int>(text.size()),
            reinterpret_cast<char *>(raw_.data() + offset), static_cast<int>(capacity), nullptr, nullptr);
        assert(converted > 0);
        raw_.resize(offset + static_cast<std::size_t>(converted));
    }

    void start_line()
    {
        if (!line_started_)
        {
            line_start_ = context_.screen().cursor_position();
            line_started_ = true;
        }
    }

    void write_echo_text(std::u16string_view text)
    {
        auto &screen = context_.screen();
        auto &state = context_.state();
        (void)screen.write_text_lines(text, state.measurement, state.ambiguous_is_wide, state.default_style,
                                      state.auto_wrap(), state.scroll_top(), state.scroll_bottom(),
                                      consoleinput::is_ascii_text(text), state.default_hyperlink);
    }

    void redraw_line()
    {
        if (!context_.state().echo_input())
        {
            return;
        }

        start_line();
        auto &screen = context_.screen();
        auto &state = context_.state();
        const auto text = line_.text();
        const bool append_only = line_.cursor() == text.size() && text.size() >= line_echo_text_.size() &&
                                 std::u16string_view{text}.substr(0, line_echo_text_.size()) == line_echo_text_;
        if (append_only)
        {
            const auto suffix = text.substr(line_echo_text_.size());
            write_echo_text(suffix);
            line_echo_columns_ += static_cast<std::size_t>(
                std::max(screen::text_width_for(state.measurement, suffix, state.ambiguous_is_wide), 0));
        }
        else
        {
            screen.set_cursor_position(line_start_);
            if (line_echo_columns_ != 0)
            {
                blanks_.assign(line_echo_columns_, u' ');
                write_echo_text(std::u16string_view{blanks_.data(), blanks_.size()});
            }
            screen.set_cursor_position(line_start_);
            write_echo_text(text);
            line_echo_columns_ = static_cast<std::size_t>(
                std::max(screen::text_width_for(state.measurement, text, state.ambiguous_is_wide), 0));
        }
        line_echo_text_.assign(text);
        const auto cursor_units = std::min(line_.cursor(), text.size());
        const auto cursor_columns = std::max(
            screen::text_width_for(state.measurement, text.substr(0, cursor_units), state.ambiguous_is_wide), 0);
        screen.set_cursor_position(screen::coord{line_start_.x + cursor_columns, line_start_.y});
    }

    void append_line_bytes()
    {
        redraw_line();
        const auto text = line_.text();
        append_input_text(text);
        push_byte('\r');
        push_byte('\n');
        if (context_.state().echo_input())
        {
            write_echo_text(u"\r\n");
        }
        reset_line_session();
    }

    [[nodiscard]] static std::uint64_t request_identifier(const coreio::io_msg &message) noexcept
    {
        return std::bit_cast<std::uint64_t>(message.descriptor.Identifier);
    }

    [[nodiscard]] bool owns_line(const coreio::io_msg &message) const noexcept
    {
        return line_owner_active_ &&
               line_owner_process_ == static_cast<std::uintptr_t>(message.descriptor.Process) &&
               line_owner_identifier_ == request_identifier(message);
    }

    void set_line_owner(const coreio::io_msg &message) noexcept
    {
        line_owner_active_ = true;
        line_owner_process_ = static_cast<std::uintptr_t>(message.descriptor.Process);
        line_owner_identifier_ = request_identifier(message);
    }

    void release_line_owner(const coreio::io_msg &message) noexcept
    {
        if (!owns_line(message))
        {
            return;
        }
        line_owner_active_ = false;
        line_owner_process_ = 0;
        line_owner_identifier_ = 0;
    }

    void reset_line_session() noexcept
    {
        line_.reset();
        line_started_ = false;
        line_echo_columns_ = 0;
        line_echo_text_.clear();
        line_owner_active_ = false;
        line_owner_process_ = 0;
        line_owner_identifier_ = 0;
    }

    void cooked_event(const consoleinput::input_event &event)
    {
        if (event.type() == consoleinput::input_event_type::text)
        {
            for (const auto character : event.text())
            {
                if (character == u'\r' || character == u'\n')
                {
                    append_line_bytes();
                }
                else
                {
                    (void)line_.insert(character);
                }
            }
            return;
        }

        if (event.type() != consoleinput::input_event_type::key || !event.key().key_down)
        {
            return;
        }

        switch (event.key().key)
        {
        case consoleinput::virtual_key::left:
            (void)line_.left();
            return;
        case consoleinput::virtual_key::right:
            (void)line_.right();
            return;
        case consoleinput::virtual_key::home:
            (void)line_.home();
            return;
        case consoleinput::virtual_key::end:
            (void)line_.end();
            return;
        case consoleinput::virtual_key::del:
            (void)line_.del();
            return;
        case consoleinput::virtual_key::insert:
            (void)line_.toggle_insert();
            return;
        default:
            break;
        }

        const auto character = event.key().character;
        if (character == 0x0D || character == 0x0A)
        {
            append_line_bytes();
        }
        else if (character == 0x08 || character == 0x7F)
        {
            (void)line_.backspace();
        }
        else if (character == 0x03)
        {
            alerted_ = true;
            reset_line_session();
        }
        else if (character == 0x1A)
        {
            eof_ = true;
        }
        else if (character >= 0x20)
        {
            (void)line_.insert(character);
        }
    }

    void ingest()
    {
        auto &events = events_;
        for (;;)
        {
            const auto count = context_.input().read_raw(events);
            if (count == 0)
            {
                return;
            }

            const bool line_input = context_.state().line_input();
            for (std::size_t i = 0; i < count; ++i)
            {
                if (line_input)
                {
                    cooked_event(events[i]);
                    redraw_line();
                    continue;
                }

                const auto &event = events[i];
                if (event.type() == consoleinput::input_event_type::text)
                {
                    append_input_text(event.text());
                }
                else if (event.type() == consoleinput::input_event_type::key && event.key().key_down &&
                         event.key().character != 0)
                {
                    const auto character = event.key().character;
                    append_input_text(std::u16string_view{&character, 1});
                }
            }
        }
    }

    console::console_context &context_;
    std::array<consoleinput::input_event, 128> events_{};
    utility::raw_u8buffer raw_;
    std::size_t raw_offset_{};

    void compact_raw()
    {
        if (raw_offset_ != 0 && (raw_offset_ >= 4096 || raw_offset_ == raw_.size()))
        {
            if (raw_offset_ == raw_.size())
            {
                raw_.clear();
            }
            else
            {
                raw_.erase(raw_.begin(), raw_.begin() + static_cast<std::ptrdiff_t>(raw_offset_));
            }
            raw_offset_ = 0;
        }
    }

    void push_byte(char value)
    {
        compact_raw();
        raw_.push_back(static_cast<char8_t>(value));
    }
    // RAW_READ 在 ENABLE_LINE_INPUT 下的行会话：与 console_api 的 cooked 读各自
    // 独立——两条读 API 可以交错挂起，共用一份行缓冲会互相污染。
    // 它在行开始到 CRLF 之间有效，append_line_bytes 后复位。
    consoleinput::line_editor line_;
    std::u16string line_echo_text_;
    utility::raw_u16buffer blanks_;
    std::size_t line_echo_columns_{};
    screen::coord line_start_{};
    bool eof_{};
    bool alerted_{};
    bool line_started_{};
    bool line_owner_active_{};
    std::uintptr_t line_owner_process_{};
    std::uint64_t line_owner_identifier_{};
};

} // namespace corehost::consolehost
