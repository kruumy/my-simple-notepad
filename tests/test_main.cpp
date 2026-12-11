#include "test.h"
#include <exception>

int main()
{
    for (const auto& c : test::cases())
    {
        const int before = test::failures();
        std::printf("[ RUN  ] %s\n", c.name);
        try
        {
            c.run();
        }
        catch (const std::exception& e)
        {
            std::printf("  FAILED: threw %s\n", e.what());
            ++test::failures();
        }
        catch (...)
        {
            std::printf("  FAILED: threw an unknown exception\n");
            ++test::failures();
        }
        std::printf("[ %s ] %s\n", test::failures() == before ? " OK " : "FAIL", c.name);
    }
    std::printf("%zu tests, %d failed checks\n", test::cases().size(), test::failures());
    return test::failures() == 0 ? 0 : 1;
}
