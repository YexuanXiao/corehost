#include "box_drawing_glyphs.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>

namespace
{
bool rasterize(char16_t scalar, std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> &alpha)
{
    alpha.assign(static_cast<std::size_t>(width) * height, 0);
    return corehost::uitext::box_drawing::rasterize(scalar, width, height, alpha);
}

bool column_is_full(const std::vector<std::uint8_t> &alpha, std::uint32_t width, std::uint32_t height, std::uint32_t x)
{
    for (std::uint32_t y = 0; y < height; ++y)
    {
        if (alpha[static_cast<std::size_t>(y) * width + x] == 0)
        {
            return false;
        }
    }
    return true;
}

bool row_is_full(const std::vector<std::uint8_t> &alpha, std::uint32_t width, std::uint32_t height, std::uint32_t y)
{
    for (std::uint32_t x = 0; x < width; ++x)
    {
        if (alpha[static_cast<std::size_t>(y) * width + x] == 0)
        {
            return false;
        }
    }
    return true;
}
} // namespace

int main()
{
    constexpr std::uint32_t width = 10;
    constexpr std::uint32_t height = 20;

    if (!corehost::uitext::box_drawing::contains(0x2500) || !corehost::uitext::box_drawing::contains(0x259F) ||
        corehost::uitext::box_drawing::contains(0x24FF))
    {
        std::fprintf(stderr, "box drawing range mismatch\n");
        return EXIT_FAILURE;
    }

    for (char16_t scalar = 0x2500; scalar <= 0x259F; ++scalar)
    {
        std::vector<std::uint8_t> alpha;
        if (!rasterize(scalar, width, height, alpha))
        {
            std::fprintf(stderr, "box glyph rasterization failed scalar=%04x\n", static_cast<unsigned>(scalar));
            return EXIT_FAILURE;
        }
        bool any = false;
        for (const auto value : alpha)
        {
            any = any || value != 0;
        }
        if (!any)
        {
            std::fprintf(stderr, "empty box glyph scalar=%04x\n", static_cast<unsigned>(scalar));
            return EXIT_FAILURE;
        }
    }

    std::vector<std::uint8_t> vertical;
    if (!rasterize(0x2502, width, height, vertical))
    {
        std::fprintf(stderr, "vertical box line failed\n");
        return EXIT_FAILURE;
    }
    bool has_full_column = false;
    for (std::uint32_t x = 0; x < width; ++x)
    {
        has_full_column = has_full_column || column_is_full(vertical, width, height, x);
    }
    if (!has_full_column)
    {
        std::fprintf(stderr, "vertical box line does not span the cell\n");
        return EXIT_FAILURE;
    }

    std::vector<std::uint8_t> horizontal;
    if (!rasterize(0x2500, width, height, horizontal))
    {
        std::fprintf(stderr, "horizontal box line failed\n");
        return EXIT_FAILURE;
    }
    bool has_full_row = false;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        has_full_row = has_full_row || row_is_full(horizontal, width, height, y);
    }
    if (!has_full_row)
    {
        std::fprintf(stderr, "horizontal box line does not span the cell\n");
        return EXIT_FAILURE;
    }

    std::printf("box drawing glyphs test passed\n");
    return EXIT_SUCCESS;
}
