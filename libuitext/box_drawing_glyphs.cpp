// Copyright (c) Microsoft Corporation.
// Copyright (c) YexuanXiao.
// Licensed under the MIT license.

#include "box_drawing_glyphs.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <span>

namespace corehost::uitext::box_drawing
{

inline constexpr char32_t BoxDrawing_FirstChar = 0x2500;
inline constexpr std::uint32_t BoxDrawing_CharCount = 0xA0;

// Windows Terminal line-instruction table (BuiltinGlyphs.cpp)

enum class Shape : std::uint32_t
{
    Filled025,        // axis aligned rectangle, 25% filled
    Filled050,        // axis aligned rectangle, 50% filled
    Filled075,        // axis aligned rectangle, 75% filled
    Filled100,        // axis aligned rectangle, 100% filled
    Invert050,        // axis aligned rectangle, 50% filled (inverted)
    LightLine,        // 1/8th wide line
    HeavyLine,        // 1/4th wide line
    EmptyRect,        // axis aligned hollow rectangle
    RoundRect,        // axis aligned hollow, rounded rectangle
    FilledEllipsis,   // axis aligned, filled ellipsis
    EmptyEllipsis,    // axis aligned, hollow ellipsis
    ClosedFilledPath, // filled path, the last segment connects to the first; set endX==Pos::Min to ignore
    OpenLinePath,     // regular line path; Pos::Min positions are ignored
};

// Pos indicates a fraction between 0 and 1 and is used as a UV coordinate with a cell.
// (0,0) is in the top-left corner. Some enum entries also contain a suffix.
// This suffix indicates an offset of that many times the line width, to be added to the position.
// This allows us to store 2 floats in just 5 bits and helps with keeping the Instruction tables compact.
enum class Pos : std::uint32_t
{
    Min,
    Max,

    P_0_1,
    P_0_1_Add_0_5,
    P_1_1,
    P_1_1_Sub_0_5,

    P_1_2,
    P_1_2_Sub_0_5,
    P_1_2_Add_0_5,
    P_1_2_Sub_1,
    P_1_2_Add_1,

    P_1_4,
    P_3_4,

    P_2_6,
    P_3_6,
    P_5_6,

    P_1_8,
    P_3_8,
    P_5_8,
    P_7_8,

    P_2_9,
    P_3_9,
    P_5_9,
    P_6_9,
    P_8_9,

    P_2_12,
    P_3_12,
    P_5_12,
    P_6_12,
    P_8_12,
    P_9_12,
    P_11_12,
};

inline constexpr float Pos_Lut[][2] = {
    /* Pos::Min         */ {-0.5f, 0.0f},
    /* Pos::Max         */ {1.5f, 0.0f},

    /* Pos::P_0_1         */ {0.0f, 0.0f},
    /* Pos::P_0_1_Add_0_5 */ {0.0f, 0.5f},
    /* Pos::P_1_1         */ {1.0f, 0.0f},
    /* Pos::P_1_1_Sub_0_5 */ {1.0f, -0.5f},

    /* Pos::P_1_2         */ {1.0f / 2.0f, 0.0f},
    /* Pos::P_1_2_Sub_0_5 */ {1.0f / 2.0f, -0.5f},
    /* Pos::P_1_2_Add_0_5 */ {1.0f / 2.0f, 0.5f},
    /* Pos::P_1_2_Sub_1   */ {1.0f / 2.0f, -1.0f},
    /* Pos::P_1_2_Add_1   */ {1.0f / 2.0f, 1.0f},

    /* Pos::P_1_4         */ {1.0f / 4.0f, 0.0f},
    /* Pos::P_3_4         */ {3.0f / 4.0f, 0.0f},

    /* Pos::P_2_6         */ {2.0f / 6.0f, 0.0f},
    /* Pos::P_3_6         */ {3.0f / 6.0f, 0.0f},
    /* Pos::P_5_6         */ {5.0f / 6.0f, 0.0f},

    /* Pos::P_1_8         */ {1.0f / 8.0f, 0.0f},
    /* Pos::P_3_8         */ {3.0f / 8.0f, 0.0f},
    /* Pos::P_5_8         */ {5.0f / 8.0f, 0.0f},
    /* Pos::P_7_8         */ {7.0f / 8.0f, 0.0f},

    /* Pos::P_2_9         */ {2.0f / 9.0f, 0.0f},
    /* Pos::P_3_9         */ {3.0f / 9.0f, 0.0f},
    /* Pos::P_5_9         */ {5.0f / 9.0f, 0.0f},
    /* Pos::P_6_9         */ {6.0f / 9.0f, 0.0f},
    /* Pos::P_8_9         */ {8.0f / 9.0f, 0.0f},

    /* Pos::P_2_12        */ {2.0f / 12.0f, 0.0f},
    /* Pos::P_3_12        */ {3.0f / 12.0f, 0.0f},
    /* Pos::P_5_12        */ {5.0f / 12.0f, 0.0f},
    /* Pos::P_6_12        */ {6.0f / 12.0f, 0.0f},
    /* Pos::P_8_12        */ {8.0f / 12.0f, 0.0f},
    /* Pos::P_9_12        */ {9.0f / 12.0f, 0.0f},
    /* Pos::P_11_12       */ {11.0f / 12.0f, 0.0f},
};

union Instruction {
    struct
    {
        Shape shape : 4;
        Pos begX : 5;
        Pos begY : 5;
        Pos endX : 5;
        Pos endY : 5;
    };
    std::uint32_t value = 0;
};
static_assert(sizeof(Instruction) == sizeof(std::uint32_t));

static constexpr std::uint32_t InstructionsPerGlyph = 4;

// The rendering below is CPU alpha-mask generation so the glyphs can share the
// existing text atlas pipeline.
static constexpr Instruction BoxDrawing[BoxDrawing_CharCount][InstructionsPerGlyph] = {
    // U+2500 ─ BOX DRAWINGS LIGHT HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2501 ━ BOX DRAWINGS HEAVY HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2502 │ BOX DRAWINGS LIGHT VERTICAL
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2503 ┃ BOX DRAWINGS HEAVY VERTICAL
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2504 ┄ BOX DRAWINGS LIGHT TRIPLE DASH HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_9, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_3_9, Pos::P_1_2, Pos::P_5_9, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_6_9, Pos::P_1_2, Pos::P_8_9, Pos::P_1_2},
    },
    // U+2505 ┅ BOX DRAWINGS HEAVY TRIPLE DASH HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_9, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_3_9, Pos::P_1_2, Pos::P_5_9, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_6_9, Pos::P_1_2, Pos::P_8_9, Pos::P_1_2},
    },
    // U+2506 ┆ BOX DRAWINGS LIGHT TRIPLE DASH VERTICAL
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_9},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_3_9, Pos::P_1_2, Pos::P_5_9},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_6_9, Pos::P_1_2, Pos::P_8_9},
    },
    // U+2507 ┇ BOX DRAWINGS HEAVY TRIPLE DASH VERTICAL
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_9},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_3_9, Pos::P_1_2, Pos::P_5_9},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_6_9, Pos::P_1_2, Pos::P_8_9},
    },
    // U+2508 ┈ BOX DRAWINGS LIGHT QUADRUPLE DASH HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_12, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_3_12, Pos::P_1_2, Pos::P_5_12, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_6_12, Pos::P_1_2, Pos::P_8_12, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_9_12, Pos::P_1_2, Pos::P_11_12, Pos::P_1_2},
    },
    // U+2509 ┉ BOX DRAWINGS HEAVY QUADRUPLE DASH HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_12, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_3_12, Pos::P_1_2, Pos::P_5_12, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_6_12, Pos::P_1_2, Pos::P_8_12, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_9_12, Pos::P_1_2, Pos::P_11_12, Pos::P_1_2},
    },
    // U+250A ┊ BOX DRAWINGS LIGHT QUADRUPLE DASH VERTICAL
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_12},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_3_12, Pos::P_1_2, Pos::P_5_12},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_6_12, Pos::P_1_2, Pos::P_8_12},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_9_12, Pos::P_1_2, Pos::P_11_12},
    },
    // U+250B ┋ BOX DRAWINGS HEAVY QUADRUPLE DASH VERTICAL
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_12},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_3_12, Pos::P_1_2, Pos::P_5_12},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_6_12, Pos::P_1_2, Pos::P_8_12},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_9_12, Pos::P_1_2, Pos::P_11_12},
    },
    // U+250C ┌ BOX DRAWINGS LIGHT DOWN AND RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+250D ┍ BOX DRAWINGS DOWN LIGHT AND RIGHT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+250E ┎ BOX DRAWINGS DOWN HEAVY AND RIGHT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+250F ┏ BOX DRAWINGS HEAVY DOWN AND RIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2510 ┐ BOX DRAWINGS LIGHT DOWN AND LEFT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2511 ┑ BOX DRAWINGS DOWN LIGHT AND LEFT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2512 ┒ BOX DRAWINGS DOWN HEAVY AND LEFT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2513 ┓ BOX DRAWINGS HEAVY DOWN AND LEFT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2514 └ BOX DRAWINGS LIGHT UP AND RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2515 ┕ BOX DRAWINGS UP LIGHT AND RIGHT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2516 ┖ BOX DRAWINGS UP HEAVY AND RIGHT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2517 ┗ BOX DRAWINGS HEAVY UP AND RIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2518 ┘ BOX DRAWINGS LIGHT UP AND LEFT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2519 ┙ BOX DRAWINGS UP LIGHT AND LEFT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+251A ┚ BOX DRAWINGS UP HEAVY AND LEFT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+251B ┛ BOX DRAWINGS HEAVY UP AND LEFT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+251C ├ BOX DRAWINGS LIGHT VERTICAL AND RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+251D ┝ BOX DRAWINGS VERTICAL LIGHT AND RIGHT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+251E ┞ BOX DRAWINGS UP HEAVY AND RIGHT DOWN LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+251F ┟ BOX DRAWINGS DOWN HEAVY AND RIGHT UP LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2520 ┠ BOX DRAWINGS VERTICAL HEAVY AND RIGHT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2521 ┡ BOX DRAWINGS DOWN LIGHT AND RIGHT UP HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2522 ┢ BOX DRAWINGS UP LIGHT AND RIGHT DOWN HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2523 ┣ BOX DRAWINGS HEAVY VERTICAL AND RIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2524 ┤ BOX DRAWINGS LIGHT VERTICAL AND LEFT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2525 ┥ BOX DRAWINGS VERTICAL LIGHT AND LEFT HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2526 ┦ BOX DRAWINGS UP HEAVY AND LEFT DOWN LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2527 ┧ BOX DRAWINGS DOWN HEAVY AND LEFT UP LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2528 ┨ BOX DRAWINGS VERTICAL HEAVY AND LEFT LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2529 ┩ BOX DRAWINGS DOWN LIGHT AND LEFT UP HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252A ┪ BOX DRAWINGS UP LIGHT AND LEFT DOWN HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252B ┫ BOX DRAWINGS HEAVY VERTICAL AND LEFT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252C ┬ BOX DRAWINGS LIGHT DOWN AND HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252D ┭ BOX DRAWINGS LEFT HEAVY AND RIGHT DOWN LIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252E ┮ BOX DRAWINGS RIGHT HEAVY AND LEFT DOWN LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+252F ┯ BOX DRAWINGS DOWN LIGHT AND HORIZONTAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2530 ┰ BOX DRAWINGS DOWN HEAVY AND HORIZONTAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2531 ┱ BOX DRAWINGS RIGHT LIGHT AND LEFT DOWN HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2532 ┲ BOX DRAWINGS LEFT LIGHT AND RIGHT DOWN HEAVY
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2533 ┳ BOX DRAWINGS HEAVY DOWN AND HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2534 ┴ BOX DRAWINGS LIGHT UP AND HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2535 ┵ BOX DRAWINGS LEFT HEAVY AND RIGHT UP LIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_0_5, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2536 ┶ BOX DRAWINGS RIGHT HEAVY AND LEFT UP LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2537 ┷ BOX DRAWINGS UP LIGHT AND HORIZONTAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2538 ┸ BOX DRAWINGS UP HEAVY AND HORIZONTAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2539 ┹ BOX DRAWINGS RIGHT LIGHT AND LEFT UP HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+253A ┺ BOX DRAWINGS LEFT LIGHT AND RIGHT UP HEAVY
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+253B ┻ BOX DRAWINGS HEAVY UP AND HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+253C ┼ BOX DRAWINGS LIGHT VERTICAL AND HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+253D ┽ BOX DRAWINGS LEFT HEAVY AND RIGHT VERTICAL LIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+253E ┾ BOX DRAWINGS RIGHT HEAVY AND LEFT VERTICAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+253F ┿ BOX DRAWINGS VERTICAL LIGHT AND HORIZONTAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2540 ╀ BOX DRAWINGS UP HEAVY AND DOWN HORIZONTAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2541 ╁ BOX DRAWINGS DOWN HEAVY AND UP HORIZONTAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2542 ╂ BOX DRAWINGS VERTICAL HEAVY AND HORIZONTAL LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2543 ╃ BOX DRAWINGS LEFT UP HEAVY AND RIGHT DOWN LIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2544 ╄ BOX DRAWINGS RIGHT UP HEAVY AND LEFT DOWN LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2545 ╅ BOX DRAWINGS LEFT DOWN HEAVY AND RIGHT UP LIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2546 ╆ BOX DRAWINGS RIGHT DOWN HEAVY AND LEFT UP LIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2547 ╇ BOX DRAWINGS DOWN LIGHT AND UP HORIZONTAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2548 ╈ BOX DRAWINGS UP LIGHT AND DOWN HORIZONTAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2549 ╉ BOX DRAWINGS RIGHT LIGHT AND LEFT VERTICAL HEAVY
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+254A ╊ BOX DRAWINGS LEFT LIGHT AND RIGHT VERTICAL HEAVY
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+254B ╋ BOX DRAWINGS HEAVY VERTICAL AND HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+254C ╌ BOX DRAWINGS LIGHT DOUBLE DASH HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_6, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_3_6, Pos::P_1_2, Pos::P_5_6, Pos::P_1_2},
    },
    // U+254D ╍ BOX DRAWINGS HEAVY DOUBLE DASH HORIZONTAL
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_2_6, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_3_6, Pos::P_1_2, Pos::P_5_6, Pos::P_1_2},
    },
    // U+254E ╎ BOX DRAWINGS LIGHT DOUBLE DASH VERTICAL
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_6},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_3_6, Pos::P_1_2, Pos::P_5_6},
    },
    // U+254F ╏ BOX DRAWINGS HEAVY DOUBLE DASH VERTICAL
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_2_6},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_3_6, Pos::P_1_2, Pos::P_5_6},
    },
    // U+2550 ═ BOX DRAWINGS DOUBLE HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
    },
    // U+2551 ║ BOX DRAWINGS DOUBLE VERTICAL
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1},
    },
    // U+2552 ╒ BOX DRAWINGS DOWN SINGLE AND RIGHT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2553 ╓ BOX DRAWINGS DOWN DOUBLE AND RIGHT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2554 ╔ BOX DRAWINGS DOUBLE DOWN AND RIGHT
    {
        Instruction{Shape::EmptyRect, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_1, Pos::Max, Pos::Max},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::P_1_2_Add_1, Pos::Max, Pos::Max},
    },
    // U+2555 ╕ BOX DRAWINGS DOWN SINGLE AND LEFT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2_Add_0_5, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2_Add_0_5, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2556 ╖ BOX DRAWINGS DOWN DOUBLE AND LEFT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
    },
    // U+2557 ╗ BOX DRAWINGS DOUBLE DOWN AND LEFT
    {
        Instruction{Shape::EmptyRect, Pos::Min, Pos::P_1_2_Sub_1, Pos::P_1_2_Add_1, Pos::Max},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_1, Pos::Max},
    },
    // U+2558 ╘ BOX DRAWINGS UP SINGLE AND RIGHT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_0_5, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1},
    },
    // U+2559 ╙ BOX DRAWINGS UP DOUBLE AND RIGHT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2_Add_0_5},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2_Add_0_5},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+255A ╚ BOX DRAWINGS DOUBLE UP AND RIGHT
    {
        Instruction{Shape::EmptyRect, Pos::P_1_2_Sub_1, Pos::Min, Pos::Max, Pos::P_1_2_Add_1},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::Min, Pos::Max, Pos::P_1_2_Sub_1},
    },
    // U+255B ╛ BOX DRAWINGS UP SINGLE AND LEFT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2_Add_0_5, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2_Add_0_5, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1},
    },
    // U+255C ╜ BOX DRAWINGS UP DOUBLE AND LEFT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2_Add_0_5},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2_Add_0_5},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2},
    },
    // U+255D ╝ BOX DRAWINGS DOUBLE UP AND LEFT
    {
        Instruction{Shape::EmptyRect, Pos::Min, Pos::Min, Pos::P_1_2_Add_1, Pos::P_1_2_Add_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::Min, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_1},
    },
    // U+255E ╞ BOX DRAWINGS VERTICAL SINGLE AND RIGHT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+255F ╟ BOX DRAWINGS VERTICAL DOUBLE AND RIGHT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2560 ╠ BOX DRAWINGS DOUBLE VERTICAL AND RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::Min, Pos::Max, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::P_1_2_Add_1, Pos::Max, Pos::Max},
    },
    // U+2561 ╡ BOX DRAWINGS VERTICAL SINGLE AND LEFT DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2562 ╢ BOX DRAWINGS VERTICAL DOUBLE AND LEFT SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Sub_1, Pos::P_1_2},
    },
    // U+2563 ╣ BOX DRAWINGS DOUBLE VERTICAL AND LEFT
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::Min, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_1, Pos::Max},
    },
    // U+2564 ╤ BOX DRAWINGS DOWN SINGLE AND HORIZONTAL DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2565 ╥ BOX DRAWINGS DOWN DOUBLE AND HORIZONTAL SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_1_2, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_1_2, Pos::P_1_2_Add_1, Pos::P_1_1},
    },
    // U+2566 ╦ BOX DRAWINGS DOUBLE DOWN AND HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_1, Pos::Max},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::P_1_2_Add_1, Pos::Max, Pos::Max},
    },
    // U+2567 ╧ BOX DRAWINGS UP SINGLE AND HORIZONTAL DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2_Sub_1},
    },
    // U+2568 ╨ BOX DRAWINGS UP DOUBLE AND HORIZONTAL SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_2},
    },
    // U+2569 ╩ BOX DRAWINGS DOUBLE UP AND HORIZONTAL
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::Min, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::Min, Pos::Max, Pos::P_1_2_Sub_1},
    },
    // U+256A ╪ BOX DRAWINGS VERTICAL SINGLE AND HORIZONTAL DOUBLE
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1, Pos::P_1_2_Add_1},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+256B ╫ BOX DRAWINGS VERTICAL DOUBLE AND HORIZONTAL SINGLE
    {
        Instruction{Shape::LightLine, Pos::P_1_2_Sub_1, Pos::P_0_1, Pos::P_1_2_Sub_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_1_2_Add_1, Pos::P_0_1, Pos::P_1_2_Add_1, Pos::P_1_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+256C ╬ BOX DRAWINGS DOUBLE VERTICAL AND HORIZONTAL
    {
        Instruction{Shape::EmptyRect, Pos::Min, Pos::Min, Pos::P_1_2_Sub_1, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::Min, Pos::Max, Pos::P_1_2_Sub_1},
        Instruction{Shape::EmptyRect, Pos::Min, Pos::P_1_2_Add_1, Pos::P_1_2_Sub_1, Pos::Max},
        Instruction{Shape::EmptyRect, Pos::P_1_2_Add_1, Pos::P_1_2_Add_1, Pos::Max, Pos::Max},
    },
    // U+256D ╭ BOX DRAWINGS LIGHT ARC DOWN AND RIGHT
    {
        Instruction{Shape::RoundRect, Pos::P_1_2, Pos::P_1_2, Pos::Max, Pos::Max},
    },
    // U+256E ╮ BOX DRAWINGS LIGHT ARC DOWN AND LEFT
    {
        Instruction{Shape::RoundRect, Pos::Min, Pos::P_1_2, Pos::P_1_2, Pos::Max},
    },
    // U+256F ╯ BOX DRAWINGS LIGHT ARC UP AND LEFT
    {
        Instruction{Shape::RoundRect, Pos::Min, Pos::Min, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2570 ╰ BOX DRAWINGS LIGHT ARC UP AND RIGHT
    {
        Instruction{Shape::RoundRect, Pos::P_1_2, Pos::Min, Pos::Max, Pos::P_1_2},
    },
    // U+2571 ╱ BOX DRAWINGS LIGHT DIAGONAL UPPER RIGHT TO LOWER LEFT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1, Pos::P_0_1},
    },
    // U+2572 ╲ BOX DRAWINGS LIGHT DIAGONAL UPPER LEFT TO LOWER RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2573 ╳ BOX DRAWINGS LIGHT DIAGONAL CROSS
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1, Pos::P_0_1},
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2574 ╴ BOX DRAWINGS LIGHT LEFT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2575 ╵ BOX DRAWINGS LIGHT UP
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2576 ╶ BOX DRAWINGS LIGHT RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2577 ╷ BOX DRAWINGS LIGHT DOWN
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2578 ╸ BOX DRAWINGS HEAVY LEFT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2579 ╹ BOX DRAWINGS HEAVY UP
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+257A ╺ BOX DRAWINGS HEAVY RIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+257B ╻ BOX DRAWINGS HEAVY DOWN
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+257C ╼ BOX DRAWINGS LIGHT LEFT AND HEAVY RIGHT
    {
        Instruction{Shape::LightLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+257D ╽ BOX DRAWINGS LIGHT UP AND HEAVY DOWN
    {
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+257E ╾ BOX DRAWINGS HEAVY LEFT AND LIGHT RIGHT
    {
        Instruction{Shape::HeavyLine, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_2},
    },
    // U+257F ╿ BOX DRAWINGS HEAVY UP AND LIGHT DOW
    {
        Instruction{Shape::HeavyLine, Pos::P_1_2, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::LightLine, Pos::P_1_2, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2580 ▀ UPPER HALF BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_2},
    },
    // U+2581 ▁ LOWER ONE EIGHTH BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_7_8, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2582 ▂ LOWER ONE QUARTER BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_3_4, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2583 ▃ LOWER THREE EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_5_8, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2584 ▄ LOWER HALF BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2585 ▅ LOWER FIVE EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_3_8, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2586 ▆ LOWER THREE QUARTERS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_4, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2587 ▇ LOWER SEVEN EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_8, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2588 █ FULL BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2589 ▉ LEFT SEVEN EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_7_8, Pos::P_1_1},
    },
    // U+258A ▊ LEFT THREE QUARTERS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_3_4, Pos::P_1_1},
    },
    // U+258B ▋ LEFT FIVE EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_5_8, Pos::P_1_1},
    },
    // U+258C ▌ LEFT HALF BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
    },
    // U+258D ▍ LEFT THREE EIGHTHS BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_3_8, Pos::P_1_1},
    },
    // U+258E ▎ LEFT ONE QUARTER BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_4, Pos::P_1_1},
    },
    // U+258F ▏ LEFT ONE EIGHTH BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_8, Pos::P_1_1},
    },
    // U+2590 ▐ RIGHT HALF BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2591 ░ LIGHT SHADE
    {
        Instruction{Shape::Filled025, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2592 ▒ MEDIUM SHADE
    {
        Instruction{Shape::Filled050, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2593 ▓ DARK SHADE
    {
        Instruction{Shape::Filled075, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2594 ▔ UPPER ONE EIGHTH BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_1, Pos::P_1_8},
    },
    // U+2595 ▕ RIGHT ONE EIGHTH BLOCK
    {
        Instruction{Shape::Filled100, Pos::P_7_8, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2596 ▖ QUADRANT LOWER LEFT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
    },
    // U+2597 ▗ QUADRANT LOWER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_1},
    },
    // U+2598 ▘ QUADRANT UPPER LEFT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
    },
    // U+2599 ▙ QUADRANT UPPER LEFT AND LOWER LEFT AND LOWER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_1},
    },
    // U+259A ▚ QUADRANT UPPER LEFT AND LOWER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1, Pos::P_1_1},
    },
    // U+259B ▛ QUADRANT UPPER LEFT AND UPPER RIGHT AND LOWER LEFT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_1},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_2},
    },
    // U+259C ▜ QUADRANT UPPER LEFT AND UPPER RIGHT AND LOWER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
    // U+259D ▝ QUADRANT UPPER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_2},
    },
    // U+259E ▞ QUADRANT UPPER RIGHT AND LOWER LEFT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_2},
    },
    // U+259F ▟ QUADRANT UPPER RIGHT AND LOWER LEFT AND LOWER RIGHT
    {
        Instruction{Shape::Filled100, Pos::P_0_1, Pos::P_1_2, Pos::P_1_2, Pos::P_1_1},
        Instruction{Shape::Filled100, Pos::P_1_2, Pos::P_0_1, Pos::P_1_1, Pos::P_1_1},
    },
};

constexpr float shape_epsilon = 0.01f;

void put_pixel(std::span<std::uint8_t> alpha, std::uint32_t width, std::uint32_t height, int x, int y,
               std::uint8_t value) noexcept
{
    if (x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= width || static_cast<std::uint32_t>(y) >= height)
    {
        return;
    }
    auto &pixel = alpha[static_cast<std::size_t>(y) * width + static_cast<std::uint32_t>(x)];
    pixel = std::max(pixel, value);
}

void fill_rect(std::span<std::uint8_t> alpha, std::uint32_t width, std::uint32_t height, float x0, float y0, float x1,
               float y1, std::uint8_t value) noexcept
{
    if (x0 > x1)
    {
        std::swap(x0, x1);
    }
    if (y0 > y1)
    {
        std::swap(y0, y1);
    }

    if (x1 <= 0.0f || x0 >= static_cast<float>(width) || y1 <= 0.0f || y0 >= static_cast<float>(height))
    {
        return;
    }

    auto left = std::clamp(static_cast<int>(std::lround(x0)), 0, static_cast<int>(width));
    auto right = std::clamp(static_cast<int>(std::lround(x1)), 0, static_cast<int>(width));
    auto top = std::clamp(static_cast<int>(std::lround(y0)), 0, static_cast<int>(height));
    auto bottom = std::clamp(static_cast<int>(std::lround(y1)), 0, static_cast<int>(height));
    if (right <= left && x1 > x0)
    {
        right = std::min(static_cast<int>(width), left + 1);
    }
    if (bottom <= top && y1 > y0)
    {
        bottom = std::min(static_cast<int>(height), top + 1);
    }
    if (right <= left || bottom <= top)
    {
        return;
    }

    for (auto y = top; y < bottom; ++y)
    {
        for (auto x = left; x < right; ++x)
        {
            put_pixel(alpha, width, height, x, y, value);
        }
    }
}

void draw_line(std::span<std::uint8_t> alpha, std::uint32_t width, std::uint32_t height, float x0, float y0, float x1,
               float y1, float thickness) noexcept
{
    const auto dx = x1 - x0;
    const auto dy = y1 - y0;
    if (std::abs(dx) <= shape_epsilon)
    {
        const auto center = (x0 + x1) * 0.5f;
        fill_rect(alpha, width, height, center - thickness * 0.5f, std::min(y0, y1), center + thickness * 0.5f,
                  std::max(y0, y1), 0xFF);
        return;
    }
    if (std::abs(dy) <= shape_epsilon)
    {
        const auto center = (y0 + y1) * 0.5f;
        fill_rect(alpha, width, height, std::min(x0, x1), center - thickness * 0.5f, std::max(x0, x1),
                  center + thickness * 0.5f, 0xFF);
        return;
    }

    const auto length_squared = dx * dx + dy * dy;
    const auto radius = thickness * 0.5f;
    const auto radius_squared = radius * radius;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto px = static_cast<float>(x) + 0.5f;
            const auto py = static_cast<float>(y) + 0.5f;
            const auto t = std::clamp(((px - x0) * dx + (py - y0) * dy) / length_squared, 0.0f, 1.0f);
            const auto qx = x0 + t * dx - px;
            const auto qy = y0 + t * dy - py;
            if (qx * qx + qy * qy <= radius_squared)
            {
                put_pixel(alpha, width, height, static_cast<int>(x), static_cast<int>(y), 0xFF);
            }
        }
    }
}

void draw_empty_rect(std::span<std::uint8_t> alpha, std::uint32_t width, std::uint32_t height, float x0, float y0,
                     float x1, float y1, float line_width) noexcept
{
    if (x0 > x1)
    {
        std::swap(x0, x1);
    }
    if (y0 > y1)
    {
        std::swap(y0, y1);
    }

    const auto thickness = std::max(1.0f, std::round(line_width));
    fill_rect(alpha, width, height, x0, y0, x0 + thickness, y1, 0xFF);
    fill_rect(alpha, width, height, x1 - thickness, y0, x1, y1, 0xFF);
    fill_rect(alpha, width, height, x0, y0, x1, y0 + thickness, 0xFF);
    fill_rect(alpha, width, height, x0, y1 - thickness, x1, y1, 0xFF);
}

void draw_round_rect(std::span<std::uint8_t> alpha, std::uint32_t width, std::uint32_t height, float x0, float y0,
                     float x1, float y1, float line_width, float corner_radius) noexcept
{
    if (x0 > x1)
    {
        std::swap(x0, x1);
    }
    if (y0 > y1)
    {
        std::swap(y0, y1);
    }

    const auto center_x = (x0 + x1) * 0.5f;
    const auto center_y = (y0 + y1) * 0.5f;
    const auto half_width = (x1 - x0) * 0.5f;
    const auto half_height = (y1 - y0) * 0.5f;
    const auto radius = std::min(corner_radius, std::min(half_width, half_height));
    const auto stroke = std::max(1.0f, line_width);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto qx = std::abs(static_cast<float>(x) + 0.5f - center_x) - (half_width - radius);
            const auto qy = std::abs(static_cast<float>(y) + 0.5f - center_y) - (half_height - radius);
            const auto outside_x = std::max(qx, 0.0f);
            const auto outside_y = std::max(qy, 0.0f);
            const auto distance =
                std::sqrt(outside_x * outside_x + outside_y * outside_y) + std::min(std::max(qx, qy), 0.0f) - radius;
            if (std::abs(distance) <= stroke * 0.5f)
            {
                put_pixel(alpha, width, height, static_cast<int>(x), static_cast<int>(y), 0xFF);
            }
        }
    }
}

bool contains(char16_t scalar) noexcept
{
    return scalar >= 0x2500 && scalar <= 0x259F;
}

bool rasterize(char16_t scalar, std::uint32_t width, std::uint32_t height, std::span<std::uint8_t> alpha) noexcept
{
    assert(contains(scalar));
    assert(width != 0);
    assert(height != 0);
    assert(alpha.size() == static_cast<std::size_t>(width) * height);

    std::fill(alpha.begin(), alpha.end(), std::uint8_t{0});

    const auto light_line_width = std::max(1.0f, std::round(static_cast<float>(width) / 6.0f));
    const auto corner_radius = std::min(light_line_width * 5.0f, static_cast<float>(std::min(width, height)) * 0.5f);
    const auto &instructions = BoxDrawing[scalar - 0x2500];

    for (const auto &instruction : instructions)
    {
        if (instruction.value == 0)
        {
            break;
        }

        const auto shape = instruction.shape;
        auto beg_x = Pos_Lut[static_cast<std::size_t>(instruction.begX)][0] * static_cast<float>(width);
        auto beg_y = Pos_Lut[static_cast<std::size_t>(instruction.begY)][0] * static_cast<float>(height);
        auto end_x = Pos_Lut[static_cast<std::size_t>(instruction.endX)][0] * static_cast<float>(width);
        auto end_y = Pos_Lut[static_cast<std::size_t>(instruction.endY)][0] * static_cast<float>(height);

        beg_x += Pos_Lut[static_cast<std::size_t>(instruction.begX)][1] * light_line_width;
        beg_y += Pos_Lut[static_cast<std::size_t>(instruction.begY)][1] * light_line_width;
        end_x += Pos_Lut[static_cast<std::size_t>(instruction.endX)][1] * light_line_width;
        end_y += Pos_Lut[static_cast<std::size_t>(instruction.endY)][1] * light_line_width;

        const auto line_width = shape == Shape::HeavyLine ? light_line_width * 2.0f : light_line_width;
        const auto half = line_width * 0.5f;
        const auto is_hollow = shape == Shape::EmptyRect;
        const auto is_round = shape == Shape::RoundRect;
        const auto is_line = shape == Shape::LightLine || shape == Shape::HeavyLine;
        const auto is_line_x = is_line && std::abs(beg_x - end_x) <= shape_epsilon;
        const auto is_line_y = is_line && std::abs(beg_y - end_y) <= shape_epsilon;

        // EmptyRect is rasterized from its outer edges, while line and
        // rounded-rectangle instructions are centered on their positions.
        const auto left = is_hollow  ? std::round(beg_x - half)
                          : is_round ? std::round(beg_x)
                                     : std::round(beg_x - (is_line_x ? half : 0.0f)) + (is_line_x ? half : 0.0f);
        const auto top = is_hollow  ? std::round(beg_y - half)
                         : is_round ? std::round(beg_y)
                                    : std::round(beg_y - (is_line_y ? half : 0.0f)) + (is_line_y ? half : 0.0f);
        const auto right = is_hollow  ? std::round(end_x + half)
                           : is_round ? std::round(end_x)
                                      : std::round(end_x + (is_line_x ? half : 0.0f)) - (is_line_x ? half : 0.0f);
        const auto bottom = is_hollow  ? std::round(end_y + half)
                            : is_round ? std::round(end_y)
                                       : std::round(end_y + (is_line_y ? half : 0.0f)) - (is_line_y ? half : 0.0f);

        switch (shape)
        {
        case Shape::Filled025:
            fill_rect(alpha, width, height, beg_x, beg_y, end_x, end_y, 64);
            break;
        case Shape::Filled050:
        case Shape::Invert050:
            fill_rect(alpha, width, height, beg_x, beg_y, end_x, end_y, 128);
            break;
        case Shape::Filled075:
            fill_rect(alpha, width, height, beg_x, beg_y, end_x, end_y, 191);
            break;
        case Shape::Filled100:
            fill_rect(alpha, width, height, beg_x, beg_y, end_x, end_y, 255);
            break;
        case Shape::LightLine:
        case Shape::HeavyLine:
            draw_line(alpha, width, height, left, top, right, bottom, line_width);
            break;
        case Shape::EmptyRect:
            draw_empty_rect(alpha, width, height, left, top, right, bottom, line_width);
            break;
        case Shape::RoundRect:
            draw_round_rect(alpha, width, height, left, top, right, bottom, line_width, corner_radius);
            break;
        case Shape::FilledEllipsis:
        case Shape::EmptyEllipsis:
        case Shape::ClosedFilledPath:
        case Shape::OpenLinePath:
            return false;
        }
    }

    return true;
}
} // namespace corehost::uitext::box_drawing