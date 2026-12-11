#include "console_theme.hpp"

#include "config.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
[[nodiscard]] double relative_luminance(corehost::config::console_color color) noexcept
{
    const auto channel = [](std::uint8_t value) noexcept {
        const auto normalized = static_cast<double>(value) / 255.0;
        return normalized <= 0.03928 ? normalized / 12.92 : std::pow((normalized + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.r) + 0.7152 * channel(color.g) + 0.0722 * channel(color.b);
}

[[nodiscard]] double contrast_ratio(corehost::config::console_color lhs, corehost::config::console_color rhs) noexcept
{
    const auto first = relative_luminance(lhs);
    const auto second = relative_luminance(rhs);
    const auto high = first > second ? first : second;
    const auto low = first > second ? second : first;
    return (high + 0.05) / (low + 0.05);
}
} // namespace

int main()
{
    using namespace corehost::config;
    using namespace corehost::window;

    const std::array schemes{one_half_light_scheme(), campbell_scheme()};
    for (const auto &scheme : schemes)
    {
        const auto background = composition_highlight_color(scheme.palette);
        const auto text = foreground_color(corehost::screen::text_style{}, scheme.palette, false);
        const auto ratio = contrast_ratio(text, background);
        if (ratio < 5.0)
        {
            std::fprintf(stderr, "composition contrast too low: %.2f\n", ratio);
            return EXIT_FAILURE;
        }
        if (background.r == scheme.background.r && background.g == scheme.background.g &&
            background.b == scheme.background.b)
        {
            std::fprintf(stderr, "composition has no visible background\n");
            return EXIT_FAILURE;
        }
    }

    std::printf("theme contrast test passed\n");
    return EXIT_SUCCESS;
}
