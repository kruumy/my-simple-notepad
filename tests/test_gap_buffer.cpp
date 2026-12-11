#include "gap_buffer.h"
#include "test.h"
#include <cstdint>
#include <random>
#include <string>
#include <vector>

using namespace simple_notepad;

namespace
{
    std::string contents(const gap_buffer<std::string>& b)
    {
        std::string s;
        for (size_t i = 0; i < b.size(); ++i)
        {
            s += b[i];
        }
        return s;
    }

    void edit(gap_buffer<std::string>& b, size_t at, size_t remove, std::string_view insert)
    {
        b.replace(at, remove, std::span<const char>(insert.data(), insert.size()));
    }

    // a delta buffer holds offsets; the tail past the hole is stored relative to tail_
    std::vector<int> contents(const gap_buffer<std::vector<int>, int>& b)
    {
        std::vector<int> v;
        for (size_t i = 0; i < b.size(); ++i)
        {
            v.push_back(b[i]);
        }
        return v;
    }

    void edit(gap_buffer<std::vector<int>, int>& b, size_t at, size_t remove, const std::vector<int>& insert)
    {
        b.replace(at, remove, insert);
    }
} // namespace

TEST("gap_buffer: empty")
{
    gap_buffer<std::string> b;
    CHECK(b.size() == 0);
    CHECK(b.partition_point([](char) { return true; }) == 0);
}

TEST("gap_buffer: constructed from items")
{
    gap_buffer<std::string> b(std::string("hello"));
    CHECK(b.size() == 5);
    CHECK(contents(b) == "hello");
    CHECK(b.back() == 'o');
}

TEST("gap_buffer: insert, remove and replace")
{
    gap_buffer<std::string> b(std::string("hello world"));
    edit(b, 5, 0, ",");
    CHECK(contents(b) == "hello, world");
    edit(b, 0, 5, "HELLO");
    CHECK(contents(b) == "HELLO, world");
    edit(b, 5, 7, "");
    CHECK(contents(b) == "HELLO");
    edit(b, 5, 0, "!!");
    CHECK(contents(b) == "HELLO!!");
    edit(b, 0, 0, ">");
    CHECK(contents(b) == ">HELLO!!");
    CHECK(b.size() == 8);
    CHECK(b.back() == '!');
}

TEST("gap_buffer: insert larger than the hole grows the buffer")
{
    gap_buffer<std::string> b(std::string("ab"));
    const std::string big(1000, 'x');
    edit(b, 1, 0, big);
    CHECK(b.size() == 1002);
    CHECK(contents(b) == "a" + big + "b");
}

TEST("gap_buffer: partition_point")
{
    gap_buffer<std::string> b(std::string("aaaabbbb"));
    CHECK(b.partition_point([](char c) { return c == 'a'; }) == 4);
    edit(b, 2, 0, "aa"); // moves the hole into the middle of the run
    CHECK(b.partition_point([](char c) { return c == 'a'; }) == 6);
    CHECK(b.partition_point([](char c) { return c == 'a'; }, 3) == 6);
    CHECK(b.partition_point([](char) { return true; }) == b.size());
    CHECK(b.partition_point([](char) { return false; }) == 0);
}

TEST("gap_buffer: view and contiguous cover a range spanning the hole")
{
    gap_buffer<std::string> b(std::string("0123456789"));
    edit(b, 5, 0, "-"); // hole right after the insert
    CHECK(b.view(0, 11) == "01234-56789");
    CHECK(b.view(3, 8) == "34-56");
    CHECK(b.view(0, 0).empty());
    edit(b, 2, 1, "Z");
    CHECK(b.view(1, 4) == "1Z3");
    CHECK(b.view(0, b.size()) == "01Z34-56789");
}

TEST("gap_buffer: runs are the parts before and after the hole")
{
    gap_buffer<std::string> b(std::string("abcdef"));
    edit(b, 3, 0, "XY");
    const auto r = b.runs();
    CHECK(std::string(r[0]) + std::string(r[1]) == "abcXYdef");
    CHECK(r[0] == "abcXY");
    CHECK(r[1] == "def");
}

TEST("gap_buffer: matches std::string under random edits")
{
    std::mt19937 rng(12345);
    std::string ref = "start";
    gap_buffer<std::string> b(ref);
    for (int i = 0; i < 2000; ++i)
    {
        const size_t at = std::uniform_int_distribution<size_t>(0, ref.size())(rng);
        const size_t remove = std::uniform_int_distribution<size_t>(0, std::min<size_t>(5, ref.size() - at))(rng);
        const std::string ins(std::uniform_int_distribution<size_t>(0, 8)(rng),
                              static_cast<char>('a' + (i % 26)));
        edit(b, at, remove, ins);
        ref.replace(at, remove, ins);
        CHECK(b.size() == ref.size());
        if (i % 50 == 0)
        {
            CHECK(contents(b) == ref);
            if (!ref.empty())
            {
                const size_t from = std::uniform_int_distribution<size_t>(0, ref.size())(rng);
                CHECK(b.view(from, ref.size()) == std::string_view(ref).substr(from));
            }
        }
    }
    CHECK(contents(b) == ref);
}

TEST("gap_buffer: delta shifts the tail after the hole")
{
    // elements after the hole read as stored + tail; shift_tail adds to all of them at once
    gap_buffer<std::vector<int>, int> b(std::vector<int>{0, 10, 20, 30});
    edit(b, 2, 0, {15}); // 0 10 15 | 20 30
    CHECK(contents(b) == (std::vector<int>{0, 10, 15, 20, 30}));
    b.shift_tail(100);
    CHECK(contents(b) == (std::vector<int>{0, 10, 15, 120, 130}));
    edit(b, 0, 0, {-1}); // moving the hole back keeps the shift on the tail
    CHECK(contents(b) == (std::vector<int>{-1, 0, 10, 15, 120, 130}));
    b.shift_tail(1);
    CHECK(contents(b) == (std::vector<int>{-1, 1, 11, 16, 121, 131})); // everything after the insert moves
}

TEST("gap_buffer: delta buffer matches a reference under random edits")
{
    std::mt19937 rng(777);
    std::vector<int> ref{1, 2, 3};
    gap_buffer<std::vector<int>, int> b(ref);
    for (int i = 0; i < 1000; ++i)
    {
        const size_t at = std::uniform_int_distribution<size_t>(0, ref.size())(rng);
        const size_t remove = std::uniform_int_distribution<size_t>(0, std::min<size_t>(3, ref.size() - at))(rng);
        std::vector<int> ins(std::uniform_int_distribution<size_t>(0, 4)(rng), i);
        edit(b, at, remove, ins);
        ref.erase(ref.begin() + static_cast<std::ptrdiff_t>(at), ref.begin() + static_cast<std::ptrdiff_t>(at + remove));
        ref.insert(ref.begin() + static_cast<std::ptrdiff_t>(at), ins.begin(), ins.end());
        // the hole now sits right after the inserted elements
        const int d = std::uniform_int_distribution<int>(-5, 5)(rng);
        b.shift_tail(d);
        for (size_t k = at + ins.size(); k < ref.size(); ++k)
        {
            ref[k] += d;
        }
        CHECK(contents(b) == ref);
    }
}
