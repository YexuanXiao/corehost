#include "safe_glyph_cache.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <span>

#if defined(_MSC_VER)
#define BENCH_NOINLINE __declspec(noinline)
#else
#define BENCH_NOINLINE __attribute__((noinline))
#endif

namespace
{
using clock_type = std::chrono::steady_clock;

BENCH_NOINLINE std::uint64_t bitmap_lookup(std::span<const char16_t> keys) noexcept
{
    std::uint64_t matches = 0;
    for (const auto key : keys)
    {
        const auto value = static_cast<std::uint16_t>(key);
        matches += (corehost::uitext::safe_bmp_glyph_bits[value >> 6] >> (value & 63)) & 1;
    }
    return matches;
}

BENCH_NOINLINE std::uint64_t binary_lookup(std::span<const char16_t> keys) noexcept
{
    std::uint64_t matches = 0;
    for (const auto key : keys)
    {
        const auto value = static_cast<std::uint16_t>(key);
        std::size_t first = 0;
        std::size_t last = corehost::uitext::safe_bmp_glyph_ranges.size();
        while (first < last)
        {
            const auto middle = first + (last - first) / 2;
            const auto &range = corehost::uitext::safe_bmp_glyph_ranges[middle];
            if (value < range.first)
            {
                last = middle;
            }
            else if (value > range.last)
            {
                first = middle + 1;
            }
            else
            {
                matches += 1;
                break;
            }
        }
    }
    return matches;
}

std::uint64_t run(clock_type::duration &elapsed, std::uint64_t (*lookup)(std::span<const char16_t>),
                  std::span<const char16_t> keys, std::uint32_t passes)
{
    const auto start = clock_type::now();
    std::uint64_t result = 0;
    for (std::uint32_t pass = 0; pass < passes; ++pass)
    {
        result += lookup(keys);
    }
    elapsed = clock_type::now() - start;
    return result;
}

double nanoseconds_per_lookup(clock_type::duration elapsed, std::size_t lookups)
{
    const auto nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    return static_cast<double>(nanoseconds) / static_cast<double>(lookups);
}
} // namespace

int main()
{
    std::array<char16_t, 0x10000> keys{};
    for (std::size_t index = 0; index < keys.size(); ++index)
    {
        keys[index] = static_cast<char16_t>(index);
    }
    std::mt19937 generator{0xC0FFEEu};
    std::shuffle(keys.begin(), keys.end(), generator);

    constexpr std::uint32_t warmup_passes = 3;
    constexpr std::uint32_t measured_passes = 128;
    const auto keys_span = std::span<const char16_t>{keys};

    // Exactly three warmup passes for each implementation before timing.
    for (std::uint32_t pass = 0; pass < warmup_passes; ++pass)
    {
        (void)bitmap_lookup(keys_span);
        (void)binary_lookup(keys_span);
    }

    clock_type::duration bitmap_elapsed{};
    clock_type::duration binary_elapsed{};
    const auto bitmap_matches = run(bitmap_elapsed, bitmap_lookup, keys_span, measured_passes);
    const auto binary_matches = run(binary_elapsed, binary_lookup, keys_span, measured_passes);
    if (bitmap_matches != binary_matches)
    {
        std::fprintf(stderr, "lookup mismatch bitmap=%llu binary=%llu\n",
                     static_cast<unsigned long long>(bitmap_matches), static_cast<unsigned long long>(binary_matches));
        return 1;
    }

    const auto lookups = static_cast<std::size_t>(keys.size()) * measured_passes;
    const auto bitmap_ns = nanoseconds_per_lookup(bitmap_elapsed, lookups);
    const auto binary_ns = nanoseconds_per_lookup(binary_elapsed, lookups);
    std::printf("lookups=%zu matches=%llu\n", lookups, static_cast<unsigned long long>(bitmap_matches));
    std::printf("bitmap: %.2f ns/lookup (%.3f ms total)\n", bitmap_ns,
                std::chrono::duration<double, std::milli>(bitmap_elapsed).count());
    std::printf("binary: %.2f ns/lookup (%.3f ms total)\n", binary_ns,
                std::chrono::duration<double, std::milli>(binary_elapsed).count());
    std::printf("bitmap speedup: %.2fx\n", binary_ns / bitmap_ns);
    return 0;
}
