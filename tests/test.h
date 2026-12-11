#pragma once

// a tiny test harness: TEST(name) registers a case, CHECK(cond) records a failure and carries on
#include <cstdio>
#include <functional>
#include <utility>
#include <vector>

namespace test
{
    struct test_case
    {
        const char* name;
        std::function<void()> run;
    };

    inline std::vector<test_case>& cases()
    {
        static std::vector<test_case> all;
        return all;
    }

    inline int& failures()
    {
        static int count = 0;
        return count;
    }

    struct registrar
    {
        registrar(const char* name, std::function<void()> run)
        {
            cases().push_back({name, std::move(run)});
        }
    };
} // namespace test

#define TEST_CONCAT2(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT2(a, b)
#define TEST(name)                                                                                                     \
    static void TEST_CONCAT(test_fn_, __LINE__)();                                                                     \
    static const test::registrar TEST_CONCAT(test_reg_, __LINE__)(name, TEST_CONCAT(test_fn_, __LINE__));              \
    static void TEST_CONCAT(test_fn_, __LINE__)()

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            ++test::failures();                                                                                        \
        }                                                                                                              \
    } while (false)
