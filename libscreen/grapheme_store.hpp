#pragma once

#include "cell.hpp"
#include "utility/raw_buffer.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace corehost::screen
{

// Screen-wide UTF-16 cluster store. Cells address it with a 24-bit offset and
// an 8-bit length. The store is append-only between explicit rebuilds; the
// caller owns capacity policy.
class grapheme_store
{
  public:
    static constexpr std::uint32_t max_offset = 0xFFFFFFu;
    static constexpr std::uint32_t max_units = max_offset + 1u; // 16,777,216
    static constexpr std::uint8_t max_cluster_length = cell::max_cluster_length;

    struct ref
    {
        cluster_offset offset{};
        std::uint8_t length{};
    };

    void reserve(std::size_t units)
    {
        units_.reserve(units);
    }

    void clear() noexcept
    {
        units_.clear();
    }

    [[nodiscard]] bool can_append(std::size_t units) const noexcept
    {
        return units > 0 && units <= max_cluster_length && units <= static_cast<std::size_t>(max_units - units_.size());
    }

    // The caller must call can_append() first. append() deliberately does not
    // rebuild or truncate; it only writes and returns the ref.
    [[nodiscard]] ref append(std::span<const char16_t> cluster)
    {
        assert(!cluster.empty());
        assert(can_append(cluster.size()));

        const auto offset = static_cast<cluster_offset>(units_.size());
        units_.append_range(cluster);
        return ref{offset, static_cast<std::uint8_t>(cluster.size())};
    }

    [[nodiscard]] std::span<const char16_t> view(ref value) const noexcept
    {
        assert(value.length != 0);
        assert(static_cast<std::size_t>(value.offset) + value.length <= units_.size());
        return std::span<const char16_t>{units_}.subspan(value.offset, value.length);
    }

    // 原地紧凑：把被 cells 引用的片段按旧地址顺序搬进连续前缀，填掉无人引用的
    // 字节，最后收缩容器。只读写 cells 的引用字段与 store 自身，不分配额外容器，
    // 也不移动 cell 本身（否则 cluster 会与位置错位）。
    //
    // O(N^2) 扫描是故意的：compact 只在 row store 容量耗尽时触发，不是渲染热路径，
    // 也不是性能瓶颈；不要为了大 O 引入额外索引或打乱 cell 的所有权。
    //
    // 关键不变式：每搬走一个片段，它的新 offset 落在 [0, written) 区间，而
    // 所有尚未搬移片段的旧 offset 都 >= written（因为搬移按旧 offset 升序进行，
    // 且目标始终 <= 源）。因此用 offset >= written 就能精确圈定未搬移集合，
    // 无需任何标记。
    template <typename Cells>
    void compact(Cells cells) noexcept
    {
        auto *base = units_.data();
        const auto total = units_.size();

        std::size_t written = 0;
        while (written < total)
        {
            std::size_t next = cells.size();
            for (std::size_t i = 0; i < cells.size(); ++i)
            {
                const auto &value = cells[i];
                if (!value.has_cluster())
                {
                    continue;
                }
                const auto offset = static_cast<std::size_t>(value.offset());
                if (offset < written)
                {
                    continue; // 已经搬过
                }
                if (next == cells.size() || !cells[next].has_cluster() ||
                    offset < static_cast<std::size_t>(cells[next].offset()))
                {
                    next = i;
                }
            }
            if (next == cells.size())
            {
                break;
            }

            auto &value = cells[next];
            const auto offset = static_cast<std::size_t>(value.offset());
            const auto length = static_cast<std::size_t>(value.length());
            assert(length != 0);
            assert(offset + length <= total);
            if (written != offset)
            {
                std::copy_n(base + offset, length, base + written);
            }
            // Same-row copies can leave several cells referring to the same
            // cluster. Move every identical ref, not just the first one.
            for (std::size_t i = 0; i < cells.size(); ++i)
            {
                auto &candidate = cells[i];
                if (!candidate.has_cluster() || static_cast<std::size_t>(candidate.offset()) != offset)
                {
                    continue;
                }
                assert(candidate.length() == length);
                candidate =
                    candidate.with_cluster_ref(static_cast<cluster_offset>(written), static_cast<std::uint8_t>(length));
            }
            value = value.with_cluster_ref(static_cast<cluster_offset>(written), static_cast<std::uint8_t>(length));
            written += length;
        }

        units_.resize(written);
        for (const auto &value : cells)
        {
            if (!value.has_cluster())
            {
                continue;
            }
            assert(static_cast<std::size_t>(value.offset()) + value.length() <= units_.size());
        }
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return units_.size();
    }

  private:
    utility::raw_byte_vector<char16_t> units_;
};

} // namespace corehost::screen
