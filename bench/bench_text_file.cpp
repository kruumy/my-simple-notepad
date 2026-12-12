// times text_file on big files: build with -DBUILD_BENCHMARKS=ON and run simple_notepad_bench
#include "text_file.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace simple_notepad;
namespace fs = std::filesystem;

namespace
{
    constexpr size_t MB = 1024 * 1024;
    constexpr int RUNS = 5;

    // a line of mostly ascii text, as source code and logs are, or of mostly non-ascii text
    std::string make_text(size_t bytes, bool multilingual)
    {
        const std::string line = multilingual ? "Grüße, 世界! Привет мир. こんにちは 🙂 naïve café — ok\n"
                                              : "int main() { return printf(\"hello, world %d\\n\", 42); } // ok\n";
        std::string text;
        text.reserve(bytes + line.size());
        while (text.size() < bytes)
        {
            text += line;
        }
        return text;
    }

    double median_ms(const std::function<void()>& work)
    {
        std::vector<double> times;
        for (int i = 0; i < RUNS; ++i)
        {
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    }

    void report(const char* name, size_t bytes, double ms)
    {
        std::printf("%-34s %8.1f ms  %8.0f MB/s\n", name, ms, static_cast<double>(bytes) / MB / (ms / 1000.0));
    }
} // namespace

int main()
{
    const fs::path dir = fs::temp_directory_path() / "simple_notepad_bench";
    fs::create_directories(dir);
    const fs::path file = dir / "big.txt";

    const std::string ascii = make_text(256 * MB, false);
    const std::string multi = make_text(256 * MB, true);

    struct load_case
    {
        const char* name;
        const std::string* text;
        text_encoding encoding;
    };
    for (const load_case c : {load_case{"open 256 MB utf-8 (code)", &ascii, text_encoding::utf8},
                              load_case{"open 256 MB utf-8 (multilingual)", &multi, text_encoding::utf8},
                              load_case{"open 256 MB utf-16 le (multilingual)", &multi, text_encoding::utf16_le},
                              load_case{"open 256 MB ansi (code)", &ascii, text_encoding::ansi}})
    {
        text_file::save(file, {*c.text, {}}, c.encoding, c.encoding == text_encoding::ansi);
        if (c.encoding == text_encoding::ansi)
        {
            // an invalid byte at the end, so detection scans everything before falling back to ansi
            std::ofstream(file, std::ios::binary | std::ios::app) << "caf\xE9";
        }
        const size_t bytes = fs::file_size(file);
        size_t sink = 0;
        report(c.name, bytes, median_ms([&] { sink += text_file::load(file).text.size(); }));
        if (sink == 0)
        {
            return 1;
        }
    }

    report("save 256 MB utf-8, lf", ascii.size(),
           median_ms([&] { text_file::save(file, {ascii, {}}, text_encoding::utf8, false); }));
    report("save 256 MB utf-8, crlf", ascii.size(),
           median_ms([&] { text_file::save(file, {ascii, {}}, text_encoding::utf8, true); }));
    report("save 256 MB utf-16 le (multilingual)", multi.size(),
           median_ms([&] { text_file::save(file, {multi, {}}, text_encoding::utf16_le, false); }));
    report("save 256 MB ansi (code)", ascii.size(),
           median_ms([&] { text_file::save(file, {ascii, {}}, text_encoding::ansi, false); }));

    std::error_code ec;
    fs::remove_all(dir, ec);
    return 0;
}
