#pragma once

#include "libinterop/cell_geometry.hpp"
#include "libscreen/text_writer.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string_view>

namespace corehost::window
{
// Owns the render-thread IME composition snapshot, its display column extent
// and its committed generation. The UI input is the source string; this object
// keeps that complete string for DirectWrite shaping and tracks whether it
// changed since the last committed frame without comparing text on every pull.
class renderer_composition_state
{
  public:
    void update_on_input(std::u16string_view text, std::uint64_t generation) noexcept
    {
        if (generation == generation_)
        {
            return;
        }
        generation_ = generation;
        text_.assign_range(text);
        build_columns();
    }

    void commit() noexcept
    {
        committed_generation_ = generation_;
    }

    [[nodiscard]] bool changed() const noexcept
    {
        return generation_ != committed_generation_;
    }

    [[nodiscard]] std::u16string_view text() const noexcept
    {
        return {text_.data(), text_.size()};
    }

    [[nodiscard]] bool active() const noexcept
    {
        return !text_.empty();
    }

    [[nodiscard]] interop::column_count columns() const noexcept
    {
        return columns_;
    }

  private:
    void build_columns()
    {
        auto columns = interop::column_count{0};
        constexpr auto maximum = std::numeric_limits<interop::column_count>::max();
        for (const auto cluster : screen::grapheme_range<config::text_measurement::graphemes, true>{
                 std::u16string_view{text_.data(), text_.size()}})
        {
            const auto cluster_columns = static_cast<interop::column_count>(std::max(cluster.width, 1));
            if (cluster_columns > maximum - columns)
            {
                columns = maximum;
                break;
            }
            columns = static_cast<interop::column_count>(columns + cluster_columns);
        }
        columns_ = columns;
    }

    utility::raw_u16buffer text_;
    std::uint64_t generation_{};
    std::uint64_t committed_generation_{};
    interop::column_count columns_{};
};
} // namespace corehost::window
