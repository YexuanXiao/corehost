#include "cell_atlas.hpp"
#include "color_cell_atlas.hpp"
#include "libcoreui/renderer_row_shaped_cache.hpp"
#include "safe_glyph_cache.hpp"
#include "text_engine.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

[[nodiscard]] std::uint8_t atlas_pixel(std::span<const std::uint8_t> pixels, std::uint32_t atlas_size, std::uint32_t x,
                                       std::uint32_t y)
{
    return pixels[static_cast<std::size_t>(y) * atlas_size + x];
}

int main()
{
    try
    {
        constexpr corehost::config::unicode_range latin{0x20, 0x7E};
        constexpr corehost::config::unicode_range emoji{0x1F300, 0x1FAFF};
        corehost::config::corehost_config settings;
        auto &fallbacks = settings.font.family_fallback_list;
        fallbacks.count = 4;
        fallbacks.entries[0] = corehost::config::font_fallback{u"Cascadia Code"};
        fallbacks.entries[1] = corehost::config::font_fallback{u"Consolas", latin};
        fallbacks.entries[2] = corehost::config::font_fallback{u"Segoe UI Emoji", emoji};
        fallbacks.entries[3] = corehost::config::font_fallback{u"Segoe UI Symbol"};
        settings.font.lang_id = u"en-US";
        corehost::uitext::text_engine engine{settings};
        std::vector<corehost::uitext::glyph_bitmap> standard_glyphs;
        engine.rasterize(u"A", standard_glyphs);
        if (standard_glyphs.empty() || !standard_glyphs.front().standard_font)
        {
            std::fprintf(stderr, "standard font detection failed\n");
            return EXIT_FAILURE;
        }
        if (!corehost::uitext::is_safe_glyph_cache_key(u'A') || !corehost::uitext::is_safe_glyph_cache_key(u'\u4E00') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u0500') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u0530') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u10A0') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u1200') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u1400') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u1F00') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u2800') ||
            !corehost::uitext::is_safe_glyph_cache_key(u'\u3300') ||
            corehost::uitext::is_safe_glyph_cache_key(u'\u0627') ||
            corehost::uitext::is_safe_glyph_cache_key(u'\u0301') ||
            corehost::uitext::is_safe_glyph_cache_key(u'\u007F'))
        {
            std::fprintf(stderr, "safe glyph cache ranges failed\n");
            return EXIT_FAILURE;
        }
        const auto metrics = engine.metrics();
        if (metrics.advance <= 0.0f || metrics.ascent <= 0.0f || metrics.descent < 0.0f)
        {
            std::fprintf(stderr, "invalid text metrics\n");
            return EXIT_FAILURE;
        }

        corehost::uitext::cell_atlas atlas{engine};
        if (atlas.find_or_add(u'\u4E00') == nullptr || atlas.find_or_add(u'\u0627') != nullptr)
        {
            std::fprintf(stderr, "glyph cache safety policy failed\n");
            return EXIT_FAILURE;
        }
        atlas.set_shared_capacity(1);
        const auto *shared_first = atlas.find_or_add(u'\u00E9');
        const auto *shared_second = atlas.find_or_add(u'\u00EA');
        if (shared_first == nullptr || shared_second == nullptr || atlas.needs_reset())
        {
            std::fprintf(stderr, "shared generation rotation failed first=%p second=%p reset=%d\n",
                         (void *)shared_first, (void *)shared_second, atlas.needs_reset());
            return EXIT_FAILURE;
        }
        atlas.begin_frame();
        {
            corehost::uitext::cell_atlas reset_atlas{engine};
            reset_atlas.set_shared_capacity(1);
            const auto *before_reset = reset_atlas.find_or_add(u'\u4E00');
            if (before_reset == nullptr)
            {
                std::fprintf(stderr, "atlas reset test could not allocate CJK glyph\n");
                return EXIT_FAILURE;
            }
            reset_atlas.reset();
            const auto *after_reset = reset_atlas.find_or_add(u'\u4E00');
            if (after_reset == nullptr)
            {
                std::fprintf(stderr, "atlas reset test could not reallocate CJK glyph\n");
                return EXIT_FAILURE;
            }
            const auto pixels = reset_atlas.pixels();
            const auto offset = static_cast<std::size_t>(after_reset->y) * reset_atlas.size() + after_reset->x;
            if (offset >= pixels.size() || pixels[offset] == 0)
            {
                std::fprintf(stderr, "atlas reset left a stale scalar glyph region\n");
                return EXIT_FAILURE;
            }
        }
        corehost::uitext::cell_atlas small_atlas{engine, 32};
        for (char16_t scalar = 0x21; scalar <= 0x7E; ++scalar)
        {
            (void)small_atlas.find_or_add(scalar);
        }
        if (!small_atlas.needs_reset())
        {
            std::fprintf(stderr, "atlas growth was not requested\n");
            return EXIT_FAILURE;
        }
        small_atlas.begin_frame();
        if (small_atlas.size() <= 32)
        {
            std::fprintf(stderr, "atlas did not grow\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::glyph_bitmap> italic_glyphs;
        engine.rasterize(u"i", italic_glyphs, corehost::uitext::font_style::italic);
        if (italic_glyphs.empty() || italic_glyphs.front().width <= 0)
        {
            std::fprintf(stderr, "italic rasterization failed\\n");
            return EXIT_FAILURE;
        }
        auto *italic_region = atlas.find_or_add_transient(u"fi", corehost::uitext::font_style::italic);
        if (italic_region == nullptr)
        {
            std::fprintf(stderr, "italic atlas failed\\n");
            return EXIT_FAILURE;
        }

        const auto *first = atlas.find_or_add(u'M');
        const auto *second = atlas.find_or_add(u'M');
        if (first == nullptr || first != second || first->width == 0 || first->height == 0 || !atlas.dirty())
        {
            std::fprintf(stderr, "cell atlas cache failed\n");
            return EXIT_FAILURE;
        }
        const auto pixels = atlas.pixels();
        const auto atlas_size = atlas.size();
        if (atlas_pixel(pixels, atlas_size, first->x - 1, first->y - 1) != 0 ||
            atlas_pixel(pixels, atlas_size, first->x + first->width, first->y + first->height) != 0)
        {
            std::fprintf(stderr, "cell atlas padding was not cleared\n");
            return EXIT_FAILURE;
        }
        atlas.clear_dirty();

        const auto *regular_m = atlas.find_or_add(u'M');
        const auto *bold_m = atlas.find_or_add(u'M', corehost::uitext::font_style::bold);
        const auto *italic_m = atlas.find_or_add(u'M', corehost::uitext::font_style::italic);
        if (regular_m == nullptr || bold_m == nullptr || italic_m == nullptr || regular_m == bold_m ||
            bold_m == italic_m || regular_m == italic_m)
        {
            std::fprintf(stderr, "glyph style cache keys failed\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::glyph_bitmap> glyphs;
        const auto *bold = atlas.find_or_add_transient(u'M', corehost::uitext::font_style::bold);
        const auto *bold_again = atlas.find_or_add_transient(u'M', corehost::uitext::font_style::bold);
        if (bold == nullptr || bold != bold_again || bold->width == 0 || bold->height == 0)
        {
            std::fprintf(stderr, "bold cell atlas failed\n");
            return EXIT_FAILURE;
        }
        const auto *bold_text = atlas.find_or_add_transient(u"M", corehost::uitext::font_style::bold);
        if (bold_text == nullptr || bold_text == bold)
        {
            std::fprintf(stderr, "transient text atlas incorrectly used scalar cache\n");
            return EXIT_FAILURE;
        }
        const auto *box_transient = atlas.find_or_add_transient(u'\u2500');
        const auto *box_cached = atlas.find_or_add(u'\u2500');
        if (box_transient == nullptr || box_transient != box_cached)
        {
            std::fprintf(stderr, "scalar transient box mask path failed\n");
            return EXIT_FAILURE;
        }

        const auto *non_bmp = atlas.find_or_add_transient(u"\U0001F600");
        if (non_bmp == nullptr || non_bmp->width == 0)
        {
            std::fprintf(stderr, "non-BMP transient atlas failed\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::atlas_region> shaped_runs;
        if (!atlas.find_or_add_transient_runs(u"\u0633\u0644\u0627\u0645", corehost::uitext::font_style::regular,
                                              shaped_runs) ||
            shaped_runs.empty())
        {
            std::fprintf(stderr, "shaped transient run failed\n");
            return EXIT_FAILURE;
        }
        for (const auto &shaped : shaped_runs)
        {
            if (atlas_pixel(pixels, atlas_size, shaped.x - 1, shaped.y - 1) != 0 ||
                atlas_pixel(pixels, atlas_size, shaped.x + shaped.width, shaped.y + shaped.height) != 0)
            {
                std::fprintf(stderr, "shaped atlas padding was not cleared\n");
                return EXIT_FAILURE;
            }
        }

        atlas.begin_frame();
        const auto *cluster = atlas.find_or_add_transient(u"e\u0301");
        if (cluster == nullptr || cluster->width == 0)
        {
            std::fprintf(stderr, "grapheme cluster transient atlas failed\n");
            return EXIT_FAILURE;
        }

        engine.rasterize(u"M", glyphs);
        if (glyphs.size() != 1)
        {
            std::fprintf(stderr, "expected one glyph cluster\n");
            return EXIT_FAILURE;
        }

        const auto &glyph = glyphs.front();
        if (glyph.width <= 0 || glyph.height <= 0 || glyph.alpha.empty())
        {
            std::fprintf(stderr, "glyph rasterization failed: %d x %d\n", glyph.width, glyph.height);
            return EXIT_FAILURE;
        }

        engine.rasterize(u"e\u0301", glyphs);
        if (glyphs.empty() || glyphs.front().alpha.empty())
        {
            std::fprintf(stderr, "combining sequence rasterization failed\n");
            return EXIT_FAILURE;
        }

        engine.rasterize(u"\U0001F600", glyphs);
        if (glyphs.empty() || glyphs.front().alpha.empty())
        {
            std::fprintf(stderr, "fallback font list failed for emoji\n");
            return EXIT_FAILURE;
        }

        engine.rasterize(u"M", glyphs, corehost::uitext::font_style::bold);
        if (glyphs.empty() || glyphs.front().alpha.empty())
        {
            std::fprintf(stderr, "bold rasterization failed\n");
            return EXIT_FAILURE;
        }

        corehost::uitext::color_cell_atlas color_atlas{engine};
        const auto color_layers = color_atlas.find_or_add(u"\U0001F600", {}, 0xCCCCCC);
        if (color_layers.empty())
        {
            std::fprintf(stderr, "color glyph atlas failed\n");
            return EXIT_FAILURE;
        }
        const auto color_layer_count = color_layers.size();
        const auto repeated_color_layers = color_atlas.find_or_add(u"\U0001F600", {}, 0xCCCCCC);
        if (repeated_color_layers.size() != color_layer_count)
        {
            std::fprintf(stderr, "color glyph atlas returned stale layers\n");
            return EXIT_FAILURE;
        }
        const std::vector<corehost::uitext::text_cell_span> emoji_cells{
            corehost::uitext::text_cell_span{
                .text_offset = 0,
                .column = 0,
                .text_length = 2,
                .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::complex_bit),
            },
        };
        std::vector<corehost::uitext::glyph_bitmap> detected_color_glyphs;
        if (!engine.rasterize(u"\U0001F600", detected_color_glyphs, corehost::uitext::font_style::regular, {},
                              emoji_cells, true) ||
            !detected_color_glyphs.empty())
        {
            std::fprintf(stderr, "monochrome-first color detection failed for emoji\n");
            return EXIT_FAILURE;
        }
        corehost::window::renderer_glyph_cache glyph_cache{engine};
        corehost::window::renderer_row_shaped_cache row_shaped;
        row_shaped.begin_frame(glyph_cache, 1, false);
        row_shaped.begin_row();
        bool row_contains_color = false;
        const auto first_row_regions = row_shaped.find_or_insert(
            0, corehost::uitext::font_style::regular, u"\U0001F600", {}, emoji_cells, glyph_cache, row_contains_color);
        bool repeated_row_contains_color = false;
        const auto repeated_row_regions =
            row_shaped.find_or_insert(0, corehost::uitext::font_style::regular, u"\U0001F600", {}, emoji_cells,
                                      glyph_cache, repeated_row_contains_color);
        row_shaped.finish_row(0, glyph_cache);
        if (!row_contains_color || !repeated_row_contains_color || !first_row_regions.empty() ||
            !repeated_row_regions.empty())
        {
            std::fprintf(stderr, "row shaped color marker cache failed\n");
            return EXIT_FAILURE;
        }
        const std::vector<corehost::uitext::text_cell_span> mixed_cells{
            corehost::uitext::text_cell_span{
                .text_offset = 0,
                .column = 0,
                .text_length = 1,
                .flags = 1,
            },
            corehost::uitext::text_cell_span{
                .text_offset = 1,
                .column = 1,
                .text_length = 2,
                .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::complex_bit),
            },
        };
        row_shaped.begin_row();
        bool mixed_contains_color = false;
        const auto mixed_row_regions =
            row_shaped.find_or_insert(0, corehost::uitext::font_style::regular, u"A\U0001F600", {}, mixed_cells,
                                      glyph_cache, mixed_contains_color);
        row_shaped.finish_row(0, glyph_cache);
        if (!mixed_contains_color || !mixed_row_regions.empty())
        {
            std::fprintf(stderr, "row shaped mixed color marker failed\n");
            return EXIT_FAILURE;
        }
        const std::vector<corehost::uitext::text_cell_span> ascii_cells{
            corehost::uitext::text_cell_span{
                .text_offset = 0,
                .column = 0,
                .text_length = 1,
                .flags = 1,
            },
        };
        row_shaped.begin_row();
        bool monochrome_contains_color = true;
        const auto monochrome_row_regions = row_shaped.find_or_insert(
            0, corehost::uitext::font_style::regular, u"A", {}, ascii_cells, glyph_cache, monochrome_contains_color);
        row_shaped.finish_row(0, glyph_cache);
        if (monochrome_contains_color || monochrome_row_regions.empty())
        {
            std::fprintf(stderr, "row shaped monochrome cache failed\n");
            return EXIT_FAILURE;
        }
        auto no_color_settings = settings;
        no_color_settings.font.color_emoji = false;
        corehost::uitext::text_engine no_color_engine{no_color_settings};
        std::vector<corehost::uitext::glyph_bitmap> no_color_glyphs;
        if (no_color_engine.rasterize(u"\U0001F600", no_color_glyphs, corehost::uitext::font_style::regular, {},
                                      emoji_cells, true))
        {
            std::fprintf(stderr, "color detection ran while color_emoji was disabled\n");
            return EXIT_FAILURE;
        }
        const auto aligned_color_layers = color_atlas.find_or_add(u"\U0001F600", {}, 0xCCCCCC, emoji_cells);
        if (aligned_color_layers.size() != color_layer_count)
        {
            std::fprintf(stderr, "cell-keyed color glyph atlas failed\n");
            return EXIT_FAILURE;
        }
        const std::u16string_view family = u"\U0001F468\u200D\U0001F469\u200D\U0001F467";
        const std::vector<corehost::uitext::text_cell_span> family_cells{
            corehost::uitext::text_cell_span{
                .text_offset = 0,
                .column = 0,
                .text_length = 8,
                .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::complex_bit),
            },
        };
        const auto family_layers = color_atlas.find_or_add(family, {}, 0xCCCCCC, family_cells);
        if (family_layers.empty())
        {
            std::fprintf(stderr, "split color cell fallback failed\n");
            return EXIT_FAILURE;
        }
        corehost::uitext::color_cell_atlas tiny_color_atlas{engine, 2};
        if (!tiny_color_atlas.find_or_add(u"\U0001F600", {}, 0xCCCCCC).empty())
        {
            std::fprintf(stderr, "color atlas failure path unexpectedly allocated layers\n");
            return EXIT_FAILURE;
        }
        const auto monochrome_first = color_atlas.find_or_add(u"PlainText", {}, 0x445566);
        const auto monochrome_second = color_atlas.find_or_add(u"PlainText", {}, 0x445566);
        if (!monochrome_first.empty() || !monochrome_second.empty())
        {
            std::fprintf(stderr, "color glyph atlas returned layers for monochrome text\n");
            return EXIT_FAILURE;
        }
        const auto mixed_layers = color_atlas.find_or_add(u"\U0001F600A", {}, 0x112233);
        bool found_monochrome = false;
        bool foreground_correct = true;
        for (const auto &layer : mixed_layers)
        {
            if (layer.kind)
            {
                continue;
            }
            found_monochrome = true;
            const auto pixel_x = static_cast<std::size_t>(layer.x) + layer.width / 2;
            const auto pixel_y = static_cast<std::size_t>(layer.y) + layer.height / 2;
            const auto index = (pixel_y * color_atlas.size() + pixel_x) * 4;
            const auto pixels = color_atlas.pixels();
            foreground_correct = pixels[index] == 0x11 && pixels[index + 1] == 0x22 && pixels[index + 2] == 0x33;
            break;
        }
        if (!found_monochrome || !foreground_correct)
        {
            std::fprintf(stderr, "color atlas did not preserve monochrome foreground\n");
            return EXIT_FAILURE;
        }

        engine.rasterize(u"ab", glyphs);
        if (glyphs.empty())
        {
            std::fprintf(stderr, "multi-character layout rasterization failed\n");
            return EXIT_FAILURE;
        }

        const auto base_dpi_advance = engine.metrics().advance;
        engine.set_dpi(192);
        if (engine.metrics().advance <= base_dpi_advance)
        {
            std::fprintf(stderr, "DPI font scaling failed\n");
            return EXIT_FAILURE;
        }
        engine.rasterize(u"M", glyphs);
        if (glyphs.empty())
        {
            std::fprintf(stderr, "high DPI glyph rasterization failed\n");
            return EXIT_FAILURE;
        }
        engine.set_dpi(96);

        std::vector<corehost::uitext::glyph_bitmap> unaligned_wide;
        engine.rasterize(u" A", unaligned_wide);
        const std::vector<corehost::uitext::text_cell_span> wide_cells{
            corehost::uitext::text_cell_span{
                .text_offset = 0,
                .column = 0,
                .text_length = 1,
                .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::whitespace_bit),
            },
            corehost::uitext::text_cell_span{
                .text_offset = 1,
                .column = 2,
                .text_length = 1,
                .flags = 1,
            },
        };
        std::vector<corehost::uitext::glyph_bitmap> aligned_wide;
        engine.rasterize(u" A", aligned_wide, corehost::uitext::font_style::regular, {}, wide_cells);
        if (unaligned_wide.size() != 1 || aligned_wide.size() != 1 ||
            std::abs(aligned_wide.front().width - unaligned_wide.front().width) > 1 ||
            aligned_wide.front().height != unaligned_wide.front().height ||
            aligned_wide.front().left <= unaligned_wide.front().left)
        {
            std::fprintf(stderr, "wide-cell single glyph alignment failed\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::glyph_bitmap> unaligned_wide_arabic;
        engine.rasterize(u" \u0627", unaligned_wide_arabic);
        std::vector<corehost::uitext::text_cell_span> wide_arabic_cells = wide_cells;
        wide_arabic_cells[1].flags |= corehost::uitext::text_cell_span::complex_bit;
        std::vector<corehost::uitext::glyph_bitmap> aligned_wide_arabic;
        engine.rasterize(u" \u0627", aligned_wide_arabic, corehost::uitext::font_style::regular, {}, wide_arabic_cells);
        if (unaligned_wide_arabic.size() != 1 || aligned_wide_arabic.size() != 1 ||
            std::abs(aligned_wide_arabic.front().width - unaligned_wide_arabic.front().width) > 1 ||
            aligned_wide_arabic.front().height != unaligned_wide_arabic.front().height ||
            aligned_wide_arabic.front().left <= unaligned_wide_arabic.front().left)
        {
            std::fprintf(stderr, "wide-cell RTL glyph alignment failed\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::glyph_bitmap> unaligned_arabic;
        engine.rasterize(u"السلام عليكم", unaligned_arabic);
        std::vector<corehost::uitext::text_cell_span> arabic_cells;
        for (std::uint16_t column = 0; column < 12; ++column)
        {
            auto flags = std::uint8_t{1};
            if (column != 6)
            {
                flags |= corehost::uitext::text_cell_span::complex_bit;
            }
            else
            {
                flags |= corehost::uitext::text_cell_span::whitespace_bit;
            }
            arabic_cells.push_back(corehost::uitext::text_cell_span{
                .text_offset = column,
                .column = column,
                .text_length = 1,
                .flags = flags,
            });
        }
        std::vector<corehost::uitext::glyph_bitmap> detected_arabic_glyphs;
        if (engine.rasterize(u"السلام عليكم", detected_arabic_glyphs, corehost::uitext::font_style::regular, {},
                             arabic_cells, true) ||
            detected_arabic_glyphs.size() != 2)
        {
            std::fprintf(stderr, "monochrome-first color detection misclassified Arabic\n");
            return EXIT_FAILURE;
        }
        std::vector<corehost::uitext::glyph_bitmap> aligned_arabic;
        engine.rasterize(u"السلام عليكم", aligned_arabic, corehost::uitext::font_style::regular, {}, arabic_cells);
        if (unaligned_arabic.size() != 2 || aligned_arabic.size() != 2 ||
            std::abs(aligned_arabic[0].width - unaligned_arabic[0].width) > 1 ||
            std::abs(aligned_arabic[1].width - unaligned_arabic[1].width) > 1 ||
            aligned_arabic[0].left <= aligned_arabic[1].left)
        {
            std::fprintf(stderr, "Arabic word grid ordering/grouping failed\n");
            return EXIT_FAILURE;
        }

        std::vector<corehost::uitext::glyph_bitmap> unaligned_tamil;
        engine.rasterize(u"மெனு Cor", unaligned_tamil);
        const std::vector<corehost::uitext::text_cell_span> tamil_cells{
            {.text_offset = 0,
             .column = 0,
             .text_length = 2,
             .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::complex_bit)},
            {.text_offset = 2,
             .column = 2,
             .text_length = 2,
             .flags = static_cast<std::uint8_t>(2 | corehost::uitext::text_cell_span::complex_bit)},
            {.text_offset = 4,
             .column = 4,
             .text_length = 1,
             .flags = static_cast<std::uint8_t>(1 | corehost::uitext::text_cell_span::whitespace_bit)},
            {.text_offset = 5, .column = 5, .text_length = 1, .flags = 1},
            {.text_offset = 6, .column = 6, .text_length = 1, .flags = 1},
            {.text_offset = 7, .column = 7, .text_length = 1, .flags = 1},
        };
        std::vector<corehost::uitext::glyph_bitmap> scaled_tamil;
        engine.rasterize(u"மெனு Cor", scaled_tamil, corehost::uitext::font_style::regular, {}, tamil_cells);
        if (unaligned_tamil.size() != 2 || scaled_tamil.size() != 2 ||
            scaled_tamil[0].width >= unaligned_tamil[0].width || scaled_tamil[0].height >= unaligned_tamil[0].height ||
            scaled_tamil[1].width != unaligned_tamil[1].width || scaled_tamil[1].height != unaligned_tamil[1].height ||
            scaled_tamil[0].left + scaled_tamil[0].width > scaled_tamil[1].left)
        {
            std::fprintf(stderr, "Tamil run scaling failed\n");
            return EXIT_FAILURE;
        }
    }
    catch (...)
    {
        std::fprintf(stderr, "text engine initialization failed\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
