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

    constexpr char16_t double_horizontal = 0x2550;
    std::vector<std::uint8_t> double_line;
    if (!rasterize(double_horizontal, width, height, double_line))
    {
        std::fprintf(stderr, "double horizontal box line failed\n");
        return EXIT_FAILURE;
    }

    {
        std::vector<std::uint8_t> eighth;
        if (!rasterize(0x258F, 3, 6, eighth) || eighth[0] == 0)
        {
            std::fprintf(stderr, "eighth block lost minimum coverage\n");
            return EXIT_FAILURE;
        }
    }

    {
        std::vector<std::uint8_t> arc;
        if (!rasterize(0x256D, width, height, arc))
        {
            std::fprintf(stderr, "rounded arc failed\n");
            return EXIT_FAILURE;
        }
        const auto at = [&](std::uint32_t x, std::uint32_t y) {
            return arc[static_cast<std::size_t>(y) * width + x] != 0;
        };
        if (!at(9, 9) || !at(9, 10) || at(9, 8) || at(9, 11) || !at(4, 13) || !at(5, 13) || at(3, 13))
        {
            std::fprintf(stderr, "rounded arc center-snapped bounds changed\n");
            return EXIT_FAILURE;
        }
    }

    constexpr char16_t corners[] = {0x2554, 0x2557, 0x255A, 0x255D};
    for (const auto corner : corners)
    {
        std::vector<std::uint8_t> alpha;
        if (!rasterize(corner, width, height, alpha))
        {
            std::fprintf(stderr, "double corner failed scalar=%04x\n", static_cast<unsigned>(corner));
            return EXIT_FAILURE;
        }

        // The side away from the corner must contain only the horizontal
        // double-line bands. A clipped EmptyRect edge must not leave a
        // one-pixel vertical artifact there.
        const auto probe_x = (corner == 0x2554 || corner == 0x255A) ? width - 1 : 0;
        for (std::uint32_t y = 0; y < height; ++y)
        {
            const auto corner_pixel = alpha[static_cast<std::size_t>(y) * width + probe_x] != 0;
            const auto horizontal_pixel = double_line[static_cast<std::size_t>(y) * width + probe_x] != 0;
            if (corner_pixel != horizontal_pixel)
            {
                std::fprintf(stderr, "double corner clip mismatch scalar=%04x y=%u\n", static_cast<unsigned>(corner),
                             y);
                return EXIT_FAILURE;
            }
        }
    }

    std::printf("box drawing glyphs test passed\n");
    return EXIT_SUCCESS;
}
