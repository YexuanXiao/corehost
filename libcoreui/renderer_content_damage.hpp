#pragma once

#include "renderer_content_window.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace corehost::window
{
// Owns content full/partial flags and the existing partial-row/band containers.
// Only the worker aggregates row results into this object from cursor/selection
// state; modules never mutate each other.
class renderer_content_damage
{
  public:
    void reset_frame() noexcept
    {
        partial_ = false;
        ranges_.clear();
    }

    void reserve(interop::row_count capacity)
    {
        ranges_.reserve(capacity);
        bands_.reserve(capacity);
    }

    void include_row(interop::row_count row, interop::row_count content_rows) noexcept
    {
        if (row >= content_rows)
        {
            return;
        }
        auto begin = row;
        auto end = static_cast<interop::row_count>(row + 1);
        auto position = ranges_.begin();
        while (position != ranges_.end() && position->second < begin)
        {
            ++position;
        }
        while (position != ranges_.end() && position->first <= end)
        {
            begin = std::min(begin, position->first);
            end = std::max(end, position->second);
            position = ranges_.erase(position);
        }
        ranges_.insert(position, {begin, end});
        partial_ = true;
    }

    void include_rows(std::span<const interop::row_count> rows, interop::row_count content_rows) noexcept
    {
        if (full_)
        {
            return;
        }
        for (const auto row : rows)
        {
            include_row(row, content_rows);
        }
    }

    void include_cursor_rows(bool full, bool old_row_valid, interop::row_count old_row, bool new_row_valid,
                             interop::row_count new_row, bool composition_old_valid,
                             interop::row_count composition_old_row, bool composition_new_valid,
                             interop::row_count composition_new_row, interop::row_count content_rows) noexcept
    {
        if (full_ || full)
        {
            include_full();
            return;
        }
        if (old_row_valid)
        {
            include_row(old_row, content_rows);
        }
        if (new_row_valid)
        {
            include_row(new_row, content_rows);
        }
        if (composition_old_valid)
        {
            include_row(composition_old_row, content_rows);
        }
        if (composition_new_valid)
        {
            include_row(composition_new_row, content_rows);
        }
    }

    void include_window_damage(const renderer_content_window &window,
                               std::span<const interop::virtual_row_index> dirty_virtual_rows, bool dirty_virtual_full,
                               std::ptrdiff_t slide_delta, interop::virtual_row_index old_window_top,
                               bool incremental_slide) noexcept
    {
        if (full_)
        {
            return;
        }
        const auto content_rows = window.window_rows();
        const auto content_top = window.window_top();
        if (!dirty_virtual_full)
        {
            for (const auto virtual_row : dirty_virtual_rows)
            {
                if (virtual_row >= content_top && virtual_row - content_top < content_rows)
                {
                    include_row(window.slot_for_virtual(virtual_row), content_rows);
                }
            }
        }
        if (slide_delta != 0 && incremental_slide)
        {
            const auto amount = static_cast<interop::virtual_row_count>(slide_delta < 0 ? -slide_delta : slide_delta);
            for (interop::virtual_row_count index = 0; index < amount; ++index)
            {
                const auto new_virtual = slide_delta > 0 ? old_window_top + content_rows + index : content_top + index;
                include_row(window.slot_for_virtual(new_virtual), content_rows);
            }
        }
    }

    void include_full() noexcept
    {
        full_ = true;
        partial_ = false;
        ranges_.clear();
        bands_.clear();
    }

    [[nodiscard]] bool full() const noexcept
    {
        return full_;
    }

    [[nodiscard]] bool partial() const noexcept
    {
        return partial_;
    }

    [[nodiscard]] std::span<const std::pair<interop::row_count, interop::row_count>> ranges() const noexcept
    {
        return ranges_;
    }

    void build_row_bands(const renderer_content_window &window, UINT content_width)
    {
        bands_.clear();
        bands_.reserve(ranges_.size());
        const auto height = static_cast<std::uint32_t>(window.surface_height_px());
        const auto row_height = window.row_height();
        for (const auto &[begin, end] : ranges_)
        {
            const auto top = static_cast<std::uint32_t>(
                std::clamp(std::ceil(static_cast<double>(begin) * row_height - 0.5), 0.0, static_cast<double>(height)));
            const auto bottom = static_cast<std::uint32_t>(
                std::clamp(std::ceil(static_cast<double>(end) * row_height - 0.5), 0.0, static_cast<double>(height)));
            assert(top < bottom);
            bands_.push_back(
                D3D12_RECT{0, static_cast<LONG>(top), static_cast<LONG>(content_width), static_cast<LONG>(bottom)});
        }
    }

    [[nodiscard]] std::span<const D3D12_RECT> row_bands() const noexcept
    {
        return bands_;
    }

    void clear_full_after_present() noexcept
    {
        full_ = false;
        partial_ = false;
    }

    void clear_partial_after_present() noexcept
    {
        partial_ = false;
    }

  private:
    bool full_{};
    bool partial_{};
    std::vector<std::pair<interop::row_count, interop::row_count>> ranges_;
    std::vector<D3D12_RECT> bands_;
};
} // namespace corehost::window
