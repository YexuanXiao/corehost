#pragma once

#include "console_kernel.hpp"
#include "condrv_io.hpp"
#include "deque.hpp"
#include "line_editor.hpp"
#include "utility/raw_buffer.hpp"

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>

namespace corehost::conpty
{

// Raw input engine, initially limited to the non-cooked byte path. Cooked line
// editing and pending server reads are intentionally not faked here.
class console_raw_ingress
{
  public:
    explicit console_raw_ingress(console::console_kernel &kernel) noexcept : kernel_{kernel}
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
        if (count == 0)
        {
            read_pending_ = true;
        }
        else
        {
            read_pending_ = false;
        }
        return count;
    }

    [[nodiscard]] bool read_pending() const noexcept
    {
        return read_pending_;
    }

    // Server RAW_READ entry. Returns true when the request completed inline;
    // false means the request is suspended until complete_pending().
    [[nodiscard]] bool handle_raw_read(coreio::io_msg &message)
    {
        const auto capacity = std::min<std::size_t>(message.descriptor.OutputSize, sizeof(message.body));
        if (capacity == 0)
        {
            coreio::prepare_completion(message, 0, 0, message.body, 0);
            return true;
        }

        const auto written = read(std::span<char>{reinterpret_cast<char *>(message.body), capacity});
        if (written != 0)
        {
            coreio::prepare_completion(message, 0, written, message.body, written);
            return true;
        }

        if (take_alerted())
        {
            coreio::prepare_completion(message, coreio::error::status_alerted, 0, nullptr, 0);
            return true;
        }

        if (eof())
        {
            eof_ = false;
            coreio::prepare_completion(message, 0, 0, nullptr, 0);
            return true;
        }

        pending_message_ = &message;
        return false;
    }

    // Called by the app when input or close arrives for a suspended RAW_READ.
    [[nodiscard]] bool complete_pending()
    {
        if (pending_message_ == nullptr)
        {
            return false;
        }

        auto &message = *pending_message_;
        const auto capacity = std::min<std::size_t>(message.descriptor.OutputSize, sizeof(message.body));
        const auto written = read(std::span<char>{reinterpret_cast<char *>(message.body), capacity});
        if (written != 0)
        {
            coreio::prepare_completion(message, 0, written, message.body, written);
            pending_message_ = nullptr;
            return true;
        }

        if (take_alerted())
        {
            coreio::prepare_completion(message, coreio::error::status_alerted, 0, nullptr, 0);
            pending_message_ = nullptr;
            return true;
        }

        if (eof())
        {
            eof_ = false;
            coreio::prepare_completion(message, 0, 0, nullptr, 0);
            pending_message_ = nullptr;
            return true;
        }

        return false;
    }

    void cancel_pending() noexcept
    {
        read_pending_ = false;
    }

    [[nodiscard]] bool pending() const noexcept
    {
        return raw_offset_ < raw_.size();
    }

    void on_input_eof() noexcept
    {
        eof_ = true;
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
    void append_utf8(char16_t character)
    {
        const auto value = static_cast<unsigned>(character);
        if (value < 0x80)
        {
            push_byte(static_cast<char>(value));
        }
        else if (value < 0x800)
        {
            push_byte(static_cast<char>(0xC0 | (value >> 6)));
            push_byte(static_cast<char>(0x80 | (value & 0x3F)));
        }
        else
        {
            push_byte(static_cast<char>(0xE0 | (value >> 12)));
            push_byte(static_cast<char>(0x80 | ((value >> 6) & 0x3F)));
            push_byte(static_cast<char>(0x80 | (value & 0x3F)));
        }
    }

    void start_line()
    {
        if (!line_started_)
        {
            const auto cursor = kernel_.screen().cursor_position();
            line_start_x_ = static_cast<std::int32_t>(cursor.x);
            line_start_y_ = static_cast<std::int32_t>(cursor.y);
            line_started_ = true;
        }
    }

    void redraw_line()
    {
        if ((kernel_.state().input_mode & 0x0004) == 0)
        {
            return;
        }

        start_line();
        auto &screen = kernel_.screen();
        auto &state = kernel_.state();
        const auto text = line_.text();
        const bool append_only = line_.cursor() == text.size() && text.size() >= line_echo_text_.size() &&
                                 std::u16string_view{text}.substr(0, line_echo_text_.size()) == line_echo_text_;
        if (append_only)
        {
            const auto suffix = text.substr(line_echo_text_.size());
            (void)kernel_.api().write_text(suffix);
            line_echo_columns_ += static_cast<std::size_t>(
                std::max(screen::text_width_for(state.measurement, suffix, state.ambiguous_is_wide), 0));
        }
        else
        {
            screen.set_cursor_position(static_cast<std::size_t>(line_start_x_),
                                       static_cast<std::size_t>(line_start_y_));
            if (line_echo_columns_ != 0)
            {
                blanks_.assign(line_echo_columns_, u' ');
                (void)kernel_.api().write_text(std::u16string_view{blanks_.data(), blanks_.size()});
            }
            screen.set_cursor_position(static_cast<std::size_t>(line_start_x_),
                                       static_cast<std::size_t>(line_start_y_));
            (void)kernel_.api().write_text(text);
            line_echo_columns_ = static_cast<std::size_t>(
                std::max(screen::text_width_for(state.measurement, text, state.ambiguous_is_wide), 0));
        }
        line_echo_text_.assign(text);
        const auto cursor_units = std::min(line_.cursor(), text.size());
        const auto cursor_columns = static_cast<std::size_t>(std::max(
            screen::text_width_for(state.measurement, text.substr(0, cursor_units), state.ambiguous_is_wide), 0));
        screen.set_cursor_position(static_cast<std::size_t>(line_start_x_) + cursor_columns,
                                   static_cast<std::size_t>(line_start_y_));
    }

    void append_line_bytes()
    {
        redraw_line();
        const auto text = line_.text();
        for (const auto character : text)
        {
            append_utf8(character);
        }
        push_byte('\r');
        push_byte('\n');
        if ((kernel_.state().input_mode & 0x0004) != 0)
        {
            (void)kernel_.api().write_text(u"\r\n");
        }
        line_.reset();
        line_started_ = false;
        line_echo_columns_ = 0;
        line_echo_text_.clear();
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
            line_.reset();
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
        std::array<consoleinput::input_event, 128> events{};
        for (;;)
        {
            const auto count = kernel_.input().read_raw(events);
            if (count == 0)
            {
                return;
            }

            const bool line_input = (kernel_.state().input_mode & 0x0002) != 0;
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
                    for (const auto character : event.text())
                    {
                        append_utf8(character);
                    }
                }
                else if (event.type() == consoleinput::input_event_type::key && event.key().key_down &&
                         event.key().character != 0)
                {
                    append_utf8(event.key().character);
                }
            }
        }
    }

    console::console_kernel &kernel_;
    utility::raw_u8buffer raw_;
    std::size_t raw_offset_{};

    void push_byte(char value)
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
        raw_.push_back(static_cast<char8_t>(value));
    }
    consoleinput::line_editor line_;
    std::u16string line_echo_text_;
    utility::raw_u16buffer blanks_;
    coreio::io_msg *pending_message_{};
    std::size_t line_echo_columns_{};
    std::int32_t line_start_x_{};
    std::int32_t line_start_y_{};
    bool eof_{};
    bool read_pending_{};
    bool alerted_{};
    bool line_started_{};
};

} // namespace corehost::conpty
