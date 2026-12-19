// The parser must expose a lossless raw output range for every completed
// result, including ground text and C0 controls, so the output path can relay
// application VT without reconstructing it.

#include "vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace
{

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

} // namespace

int main()
{
    namespace vtparser = corehost::vtparser;
    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser parser{raw};

    {
        constexpr std::u16string_view input = u"AB";
        const auto result = parser.parse(input);
        check(result.id == vtparser::vt_message_id::text_ascii, "ASCII text parses");
        check(result.raw_output == input, "text raw output preserves the input range");
        check(result.raw_sequence.empty(), "text does not masquerade as a control sequence");
        parser.reset();
    }

    {
        constexpr std::u16string_view input = u"\n";
        const auto result = parser.parse(input);
        check(result.id == vtparser::vt_message_id::line_feed, "line feed parses");
        check(result.raw_output == u"\n", "C0 raw output is preserved");
        parser.reset();
    }

    {
        const auto first = parser.parse(u"\x1b[2");
        check(first.id == vtparser::vt_message_id::continue_, "partial CSI waits");
        check(first.raw_output.empty(), "partial CSI has no completed raw output");
        const auto second = parser.parse(u";3H");
        check(second.id == vtparser::vt_message_id::cursor_position, "split CSI completes");
        check(second.raw_output == u"\x1b[2;3H", "split CSI raw output is complete");
        parser.reset();
    }

    {
        constexpr std::u16string_view input = u"\x1b[?5x";
        const auto result = parser.parse(input);
        check(result.id == vtparser::vt_message_id::unknown_sequence, "unknown CSI parses as unknown");
        check(result.raw_output == input, "unknown sequence raw output is preserved");
        parser.reset();
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "raw output parser test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("raw output parser test passed\n");
    return EXIT_SUCCESS;
}
