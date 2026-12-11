#include "test.h"

int main()
{
    for (const auto& c : test::cases())
    {
        const int before = test::failures();
        std::printf("[ RUN  ] %s\n", c.name);
        c.run();
        std::printf("[ %s ] %s\n", test::failures() == before ? " OK " : "FAIL", c.name);
    }
    std::printf("%zu tests, %d failed checks\n", test::cases().size(), test::failures());
    return test::failures() == 0 ? 0 : 1;
}
