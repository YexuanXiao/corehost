#include "utility/log.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    int evaluated = 0;
    LOG("disabled log must not evaluate: %d", ++evaluated);
    LOG_IF(++evaluated, "disabled conditional log: %d", ++evaluated);
    LOG2("disabled log2: %d", ++evaluated);
    LOG2_IF(++evaluated, "disabled conditional log2: %d", ++evaluated);
    LOG3("disabled log3: %d", ++evaluated);
    LOG3_IF(++evaluated, "disabled conditional log3: %d", ++evaluated);
    LOG_HEX("disabled", &evaluated, ++evaluated);
    LOG2_HEX("disabled", &evaluated, ++evaluated);
    LOG3_HEX("disabled", &evaluated, ++evaluated);
    LOG_HEX_IF(++evaluated, "disabled", &evaluated, ++evaluated);
    LOG2_HEX_IF(++evaluated, "disabled", &evaluated, ++evaluated);
    LOG3_HEX_IF(++evaluated, "disabled", &evaluated, ++evaluated);

    if (evaluated != 0)
    {
        std::fprintf(stderr, "disabled logging evaluated arguments %d times\n", evaluated);
        return EXIT_FAILURE;
    }
    std::printf("disabled logging leaves no side effects\n");
    return EXIT_SUCCESS;
}
