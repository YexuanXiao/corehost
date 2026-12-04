#pragma once

#include "utility/isa_features.hpp"
#include "utility/simd_support.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>

#if COREHOST_X64_SIMD
#include <immintrin.h>
#endif

namespace corehost::vtparser::simd
{

// Each backend is an independent inline function. The dispatcher selects one
// and the owning module stores it as a member function pointer.

inline std::size_t decode_ascii_scalar(const char8_t *input, std::size_t size, char16_t *output) noexcept
{
    std::size_t count = 0;
    while (count < size && input[count] < 0x80)
    {
        output[count] = static_cast<char16_t>(input[count]);
        ++count;
    }
    return count;
}

namespace detail
{
// True when `unit` belongs to the same block kind as the block already being
// scanned, so the scalar tail scan may extend it. A unit of the other kind (or
// a control character) ends the block where it starts.
[[nodiscard]] inline bool same_block_kind(char16_t unit, bool ascii_block) noexcept
{
    if (ascii_block)
    {
        return unit >= 0x20 && unit < 0x80 && unit != 0x7F;
    }
    return unit >= 0x80;
}
} // namespace detail

inline std::size_t ground_text_scalar(const char16_t *text, std::size_t size, bool &ascii) noexcept
{
    // Returns exactly one block of a single kind:
    //   - a control character or DEL (>= 0x20 fails) -> length 0, ascii = false;
    //     the caller handles it as a control character,
    //   - a run of non-ASCII units (>= 0x80)         -> length, ascii = false,
    //   - a run of printable ASCII (>= 0x20, < 0x7F) -> length, ascii = true.
    // A block therefore ends where the kind changes, which is what makes
    // "AAA你好" and "中文abc" each produce two messages.
    if (size == 0)
    {
        ascii = false;
        return 0;
    }

    const auto first = text[0];
    if ((first < 0x20) || (first == 0x7F))
    {
        ascii = false;
        return 0;
    }

    std::size_t count = 0;
    if (first >= 0x80)
    {
        while (count < size && text[count] >= 0x80)
        {
            ++count;
        }
        ascii = false;
        return count;
    }

    while (count < size)
    {
        const auto ch = text[count];
        if ((ch < 0x20) || (ch >= 0x80) || (ch == 0x7F))
        {
            break;
        }
        ++count;
    }
    ascii = true;
    return count;
}

#if COREHOST_X64_SIMD

inline COREHOST_SIMD_NOINLINE std::size_t decode_ascii_sse42(const char8_t *input, std::size_t size,
                                                             char16_t *output) noexcept
{
    std::size_t count = 0;
    while (count + 16 <= size)
    {
        const auto bytes = _mm_loadu_si128(reinterpret_cast<const __m128i *>(input + count));
        if (_mm_movemask_epi8(bytes) != 0)
            break;

        const auto low = _mm_cvtepu8_epi16(bytes);
        const auto high = _mm_cvtepu8_epi16(_mm_srli_si128(bytes, 8));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(output + count), low);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(output + count + 8), high);
        count += 16;
    }

    return count + decode_ascii_scalar(input + count, size - count, output + count);
}

inline COREHOST_SIMD_NOINLINE std::size_t ground_text_sse42(const char16_t *text, std::size_t size,
                                                            bool &ascii) noexcept
{
    if (size == 0)
    {
        ascii = false;
        return 0;
    }

    const auto first = text[0];
    if ((first < 0x20) || (first == 0x7F))
    {
        // A control character ends the text; the caller handles it as control.
        ascii = false;
        return 0;
    }

    // One block of a single kind: printable ASCII when the first unit is ASCII,
    // otherwise a run of non-ASCII units. The scan ends where the kind changes.
    const auto ascii_block = first < 0x80;
    ascii = ascii_block;

    const auto control_limit = _mm_set1_epi16(0x1F);
    const auto ascii_limit = _mm_set1_epi16(0x7F);
    const auto del = _mm_set1_epi16(0x7F);
    std::size_t count = 0;

    while (count + 8 <= size)
    {
        const auto units = _mm_loadu_si128(reinterpret_cast<const __m128i *>(text + count));
        const auto ascii_units = _mm_cmpeq_epi16(_mm_min_epu16(units, ascii_limit), units);
        const auto ascii_mask = static_cast<unsigned>(_mm_movemask_epi8(ascii_units)) & 0xAAAAu;
        const auto control = _mm_cmpeq_epi16(_mm_min_epu16(units, control_limit), units);
        const auto is_del = _mm_cmpeq_epi16(units, del);
        const auto control_mask = static_cast<unsigned>(_mm_movemask_epi8(_mm_or_si128(control, is_del))) & 0xAAAAu;

        // An ASCII block stops at a non-ASCII or control unit; a non-ASCII block
        // stops at the first unit that is ASCII (< 0x80), control included.
        const auto stop_mask = ascii_block ? ((~ascii_mask & 0xAAAAu) | control_mask) : ascii_mask;
        if (stop_mask != 0)
        {
            return count + (std::countr_zero(stop_mask) >> 1);
        }

        count += 8;
    }

    // The remaining units are fewer than one vector. Only the same kind may
    // extend this block; anything else ends it here.
    if (count != size && detail::same_block_kind(text[count], ascii_block))
    {
        return count + ground_text_scalar(text + count, size - count, ascii);
    }
    return count;
}

inline COREHOST_SIMD_NOINLINE std::size_t decode_ascii_avx2(const char8_t *input, std::size_t size,
                                                            char16_t *output) noexcept
{
    std::size_t count = 0;
    while (count + 32 <= size)
    {
        const auto bytes = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(input + count));
        if (_mm256_movemask_epi8(bytes) != 0)
            break;

        const auto low_bytes = _mm256_castsi256_si128(bytes);
        const auto high_bytes = _mm256_extracti128_si256(bytes, 1);
        const auto low = _mm256_cvtepu8_epi16(low_bytes);
        const auto high = _mm256_cvtepu8_epi16(high_bytes);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(output + count), low);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(output + count + 16), high);
        count += 32;
    }

    return count + decode_ascii_scalar(input + count, size - count, output + count);
}

inline COREHOST_SIMD_NOINLINE std::size_t ground_text_avx2(const char16_t *text, std::size_t size, bool &ascii) noexcept
{
    if (size == 0)
    {
        ascii = false;
        return 0;
    }

    const auto first = text[0];
    if ((first < 0x20) || (first == 0x7F))
    {
        // A control character ends the text; the caller handles it as control.
        ascii = false;
        return 0;
    }

    // One block of a single kind: printable ASCII when the first unit is ASCII,
    // otherwise a run of non-ASCII units. The scan ends where the kind changes.
    const auto ascii_block = first < 0x80;
    ascii = ascii_block;

    const auto control_limit = _mm256_set1_epi16(0x1F);
    const auto ascii_limit = _mm256_set1_epi16(0x7F);
    const auto del = _mm256_set1_epi16(0x7F);
    std::size_t count = 0;

    while (count + 16 <= size)
    {
        const auto units = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(text + count));
        const auto ascii_units = _mm256_cmpeq_epi16(_mm256_min_epu16(units, ascii_limit), units);
        const auto ascii_mask = static_cast<unsigned>(_mm256_movemask_epi8(ascii_units)) & 0xAAAAAAAAu;
        const auto control = _mm256_cmpeq_epi16(_mm256_min_epu16(units, control_limit), units);
        const auto is_del = _mm256_cmpeq_epi16(units, del);
        const auto control_mask =
            static_cast<unsigned>(_mm256_movemask_epi8(_mm256_or_si256(control, is_del))) & 0xAAAAAAAAu;

        // An ASCII block stops at a non-ASCII or control unit; a non-ASCII block
        // stops at the first unit that is ASCII (< 0x80), control included.
        const auto stop_mask = ascii_block ? ((~ascii_mask & 0xAAAAAAAAu) | control_mask) : ascii_mask;
        if (stop_mask != 0)
        {
            return count + (std::countr_zero(stop_mask) >> 1);
        }

        count += 16;
    }

    // The remaining units are fewer than one vector. Only the same kind may
    // extend this block; anything else ends it here.
    if (count != size && detail::same_block_kind(text[count], ascii_block))
    {
        return count + ground_text_scalar(text + count, size - count, ascii);
    }
    return count;
}

inline COREHOST_SIMD_NOINLINE std::size_t decode_ascii_avx10(const char8_t *input, std::size_t size,
                                                             char16_t *output) noexcept
{
    std::size_t count = 0;
    while (count + 64 <= size)
    {
        const auto bytes = _mm512_loadu_si512(reinterpret_cast<const void *>(input + count));
        if (_mm512_movepi8_mask(bytes) != 0)
            break;

        const auto low_bytes = _mm512_castsi512_si256(bytes);
        const auto high_bytes = _mm512_extracti64x4_epi64(bytes, 1);
        const auto low = _mm512_cvtepu8_epi16(low_bytes);
        const auto high = _mm512_cvtepu8_epi16(high_bytes);
        _mm512_storeu_si512(reinterpret_cast<void *>(output + count), low);
        _mm512_storeu_si512(reinterpret_cast<void *>(output + count + 32), high);
        count += 64;
    }

    return count + decode_ascii_scalar(input + count, size - count, output + count);
}

inline COREHOST_SIMD_NOINLINE std::size_t ground_text_avx10(const char16_t *text, std::size_t size,
                                                            bool &ascii) noexcept
{
    if (size == 0)
    {
        ascii = false;
        return 0;
    }

    const auto first = text[0];
    if ((first < 0x20) || (first == 0x7F))
    {
        // A control character ends the text; the caller handles it as control.
        ascii = false;
        return 0;
    }

    // One block of a single kind: printable ASCII when the first unit is ASCII,
    // otherwise a run of non-ASCII units. The scan ends where the kind changes.
    const auto ascii_block = first < 0x80;
    ascii = ascii_block;

    const auto control_limit = _mm512_set1_epi16(0x1F);
    const auto ascii_limit = _mm512_set1_epi16(0x7F);
    const auto non_ascii_limit = _mm512_set1_epi16(0x80);
    const auto del = _mm512_set1_epi16(0x7F);
    std::size_t count = 0;

    while (count + 32 <= size)
    {
        const auto units = _mm512_loadu_si512(reinterpret_cast<const void *>(text + count));
        const auto ascii_mask = static_cast<unsigned>(_mm512_cmple_epu16_mask(units, ascii_limit));
        const auto non_ascii_mask = static_cast<unsigned>(_mm512_cmpge_epu16_mask(units, non_ascii_limit));
        const auto control = _mm512_cmple_epu16_mask(units, control_limit);
        const auto is_del = _mm512_cmpeq_epi16_mask(units, del);
        const auto control_mask = static_cast<unsigned>(control | is_del);

        // An ASCII block stops at a non-ASCII or control unit; a non-ASCII block
        // stops at the first unit that is ASCII (< 0x80), control included.
        const auto stop_mask = ascii_block ? (non_ascii_mask | control_mask) : ascii_mask;
        if (stop_mask != 0)
        {
            return count + std::countr_zero(stop_mask);
        }

        count += 32;
    }

    // The remaining units are fewer than one vector. Only the same kind may
    // extend this block; anything else ends it here.
    if (count != size && detail::same_block_kind(text[count], ascii_block))
    {
        return count + ground_text_scalar(text + count, size - count, ascii);
    }
    return count;
}

#endif // COREHOST_X64_SIMD

using decode_ascii_function = std::size_t (*)(const char8_t *, std::size_t, char16_t *) noexcept;
using ground_text_function = std::size_t (*)(const char16_t *, std::size_t, bool &) noexcept;

inline decode_ascii_function select_decode_backend() noexcept
{
    switch (corehost::isa::detect_level())
    {
#if COREHOST_X64_SIMD
    case corehost::isa::level::avx10_1:
        return &decode_ascii_avx10;
    case corehost::isa::level::avx2:
        return &decode_ascii_avx2;
    case corehost::isa::level::sse42:
        return &decode_ascii_sse42;
#endif
    case corehost::isa::level::scalar:
    default:
        return &decode_ascii_scalar;
    }
}

inline ground_text_function select_ground_backend() noexcept
{
    switch (corehost::isa::detect_level())
    {
#if COREHOST_X64_SIMD
    case corehost::isa::level::avx10_1:
        return &ground_text_avx10;
    case corehost::isa::level::avx2:
        return &ground_text_avx2;
    case corehost::isa::level::sse42:
        return &ground_text_sse42;
#endif
    case corehost::isa::level::scalar:
    default:
        return &ground_text_scalar;
    }
}

} // namespace corehost::vtparser::simd
