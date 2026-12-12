#include "test.h"
#include "text_file.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace simple_notepad;
namespace fs = std::filesystem;

namespace
{
    // a file in a fresh temp directory that is removed with it
    struct temp_file
    {
        fs::path dir;
        fs::path path;

        explicit temp_file(const char* name)
        {
            dir = fs::temp_directory_path() /
                  ("simple_notepad_tests_" + std::to_string(std::random_device{}()) + "_" + name);
            fs::remove_all(dir);
            fs::create_directories(dir);
            path = dir / "file.txt";
        }
        temp_file(const temp_file&) = delete;
        temp_file& operator=(const temp_file&) = delete;
        ~temp_file()
        {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }

        void write(const std::string& bytes) const
        {
            std::ofstream(path, std::ios::binary) << bytes;
        }

        [[nodiscard]] std::string read() const
        {
            std::ifstream in(path, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }
    };

    text_file load_bytes(const char* name, const std::string& bytes)
    {
        const temp_file f(name);
        f.write(bytes);
        return text_file::load(f.path);
    }

    std::string save_bytes(const char* name, std::string_view text, text_encoding enc, bool crlf)
    {
        const temp_file f(name);
        const auto stamp = text_file::save(f.path, {text, {}}, enc, crlf);
        CHECK(stamp.has_value());
        return f.read();
    }
} // namespace

TEST("text_file: plain utf-8")
{
    const auto f = load_bytes("utf8", "h\xC3\xA9llo\nworld");
    CHECK(f.encoding == text_encoding::utf8);
    CHECK(f.text == "h\xC3\xA9llo\nworld");
    CHECK(!f.crlf);
    CHECK(f.stamp.has_value());
}

TEST("text_file: utf-8 with bom")
{
    const auto f = load_bytes("bom", "\xEF\xBB\xBF"
                                     "abc");
    CHECK(f.encoding == text_encoding::utf8_bom);
    CHECK(f.text == "abc");
}

TEST("text_file: utf-16 le")
{
    // BOM, "A", "é", "\r\n", "B"
    const auto f = load_bytes("le", std::string("\xFF\xFE"
                                                "A\0\xE9\0\r\0\n\0"
                                                "B\0",
                                                12));
    CHECK(f.encoding == text_encoding::utf16_le);
    CHECK(f.text == "A\xC3\xA9\nB");
    CHECK(f.crlf);
}

TEST("text_file: utf-16 be")
{
    // the same text as the le case with each unit's bytes swapped
    const auto f = load_bytes("be", std::string("\xFE\xFF\0"
                                                "A\0\xE9\0\r\0\n\0"
                                                "B",
                                                12));
    CHECK(f.encoding == text_encoding::utf16_be);
    CHECK(f.text == "A\xC3\xA9\nB");
    CHECK(f.crlf);
}

TEST("text_file: utf-16 be keeps characters whose bytes differ")
{
    // U+4E2D (CJK) is bytes 4E 2D in be; a missed swap would read it as U+2D4E
    const auto f = load_bytes("be_cjk", std::string("\xFE\xFF\x4E\x2D", 4));
    CHECK(f.encoding == text_encoding::utf16_be);
    CHECK(f.text == "\xE4\xB8\xAD");
}

TEST("text_file: utf-16 be surrogate pair")
{
    // U+1F600 is D83D DE00
    const auto f = load_bytes("be_pair", std::string("\xFE\xFF\xD8\x3D\xDE\x00", 6));
    CHECK(f.encoding == text_encoding::utf16_be);
    CHECK(f.text == "\xF0\x9F\x98\x80");
}

TEST("text_file: truncated utf-16 shows a replacement character")
{
    const auto f = load_bytes("trunc", std::string("\xFF\xFE"
                                                   "A\0"
                                                   "B",
                                                   5));
    CHECK(f.encoding == text_encoding::utf16_le);
    CHECK(f.text == "A\xEF\xBF\xBD");
}

TEST("text_file: invalid utf-8 falls back to ansi")
{
    const auto f = load_bytes("ansi", "caf\xE9");
    CHECK(f.encoding == text_encoding::ansi);
    CHECK(f.text.size() >= 4);
    CHECK(f.text.starts_with("caf"));
}

TEST("text_file: empty file")
{
    const auto f = load_bytes("empty", "");
    CHECK(f.encoding == text_encoding::utf8);
    CHECK(f.text.empty());
    CHECK(f.crlf); // new files default to crlf
}

TEST("text_file: line endings")
{
    CHECK(load_bytes("crlf", "a\r\nb\r\n").crlf);
    CHECK(load_bytes("crlf2", "a\r\nb\r\n").text == "a\nb\n");
    CHECK(!load_bytes("lf", "a\nb\n").crlf);
    CHECK(load_bytes("none", "abc").crlf);
}

TEST("text_file: load of a missing file throws")
{
    bool threw = false;
    try
    {
        (void)text_file::load(fs::temp_directory_path() / "simple_notepad_tests_does_not_exist.txt");
    }
    catch (const std::exception&)
    {
        threw = true;
    }
    CHECK(threw);
}

TEST("text_file: save utf-8 and bom")
{
    CHECK(save_bytes("s8", "a\nb", text_encoding::utf8, false) == "a\nb");
    CHECK(save_bytes("s8crlf", "a\nb", text_encoding::utf8, true) == "a\r\nb");
    CHECK(save_bytes("sbom", "a", text_encoding::utf8_bom, false) == "\xEF\xBB\xBF"
                                                                     "a");
}

TEST("text_file: save utf-16 le and be")
{
    CHECK(save_bytes("sle", "A\xC3\xA9", text_encoding::utf16_le, false) == std::string("\xFF\xFE"
                                                                                        "A\0\xE9\0",
                                                                                        6));
    CHECK(save_bytes("sbe", "A\xC3\xA9", text_encoding::utf16_be, false) == std::string("\xFE\xFF\0"
                                                                                        "A\0\xE9",
                                                                                        6));
    CHECK(save_bytes("sbe_crlf", "a\nb", text_encoding::utf16_be, true) == std::string("\xFE\xFF\0"
                                                                                       "a\0\r\0\n\0"
                                                                                       "b",
                                                                                       10));
}

TEST("text_file: save joins both runs of the body")
{
    const temp_file f("runs");
    text_file::save(f.path, {"ab\n", "cd"}, text_encoding::utf8, true);
    CHECK(f.read() == "ab\r\ncd");
    text_file::save(f.path, {"ab\n", "cd"}, text_encoding::utf16_le, false);
    CHECK(f.read() == std::string("\xFF\xFE"
                                  "a\0b\0\n\0"
                                  "c\0"
                                  "d\0",
                                  12));
}

TEST("text_file: save then load round trips every encoding")
{
    const std::string text = "line one\nline \xC3\xA9 two\n";
    for (const auto enc : {text_encoding::utf8, text_encoding::utf8_bom, text_encoding::utf16_le,
                           text_encoding::utf16_be, text_encoding::ansi})
    {
        for (const bool crlf : {true, false})
        {
            const temp_file f("roundtrip");
            text_file::save(f.path, {text, {}}, enc, crlf);
            const auto loaded = text_file::load(f.path);
            CHECK(loaded.encoding == enc);
            CHECK(loaded.text == text);
            CHECK(loaded.crlf == crlf);
        }
    }
}

TEST("text_file: save replaces the file and leaves no temp file")
{
    const temp_file f("replace");
    f.write("old contents that are longer");
    const auto stamp = text_file::save(f.path, {"new", {}}, text_encoding::utf8, false);
    CHECK(f.read() == "new");
    CHECK(stamp.has_value());
    CHECK(stamp->size == 3);
    CHECK(stamp == text_file::stamp_of(f.path));
    int files = 0;
    for ([[maybe_unused]] const auto& e : fs::directory_iterator(f.dir))
    {
        ++files;
    }
    CHECK(files == 1);
}

TEST("text_file: stamp_of")
{
    const temp_file f("stamp");
    CHECK(!text_file::stamp_of(f.path).has_value());
    f.write("abcd");
    const auto s = text_file::stamp_of(f.path);
    CHECK(s.has_value());
    CHECK(s->size == 4);
}

TEST("text_file: names and to_utf8")
{
    CHECK(std::string(text_file::encoding_name(text_encoding::utf16_be)) == "UTF-16 BE");
    CHECK(std::string(text_file::encoding_name(text_encoding::ansi)) == "ANSI");
    CHECK(text_file::to_utf8(L"é") == "\xC3\xA9");
    CHECK(text_file::to_utf8(L"").empty());
    CHECK(text_file::to_utf8(L"\U0001F600") == "\xF0\x9F\x98\x80");
}

TEST("text_file: malformed utf-8 is not taken for utf-8")
{
    CHECK(load_bytes("overlong", "a\xC0\xAF").encoding == text_encoding::ansi);        // overlong '/'
    CHECK(load_bytes("surrogate", "a\xED\xA0\x80").encoding == text_encoding::ansi);   // encoded U+D800
    CHECK(load_bytes("too_big", "a\xF4\x90\x80\x80").encoding == text_encoding::ansi); // past U+10FFFF
    CHECK(load_bytes("cut", "abc\xE4\xB8").encoding == text_encoding::ansi);           // cut-off sequence
    CHECK(load_bytes("four", "\xF0\x9F\x98\x80").encoding == text_encoding::utf8);
}

TEST("text_file: utf-16 unpaired surrogate shows a replacement character")
{
    const auto f = load_bytes("lone", std::string("\xFF\xFE\x00\xD8"
                                                  "A\0",
                                                  6));
    CHECK(f.text == "\xEF\xBF\xBD"
                    "A");
}

TEST("text_file: a malformed sequence saves as one replacement character")
{
    // a cut-off three-byte sequence, as a utf-8 bom file's body may hold, then 'A'
    CHECK(save_bytes("subpart",
                     "\xE2\x82"
                     "A",
                     text_encoding::utf16_le, false) == std::string("\xFF\xFE\xFD\xFF"
                                                                    "A\0",
                                                                    6));
    // a stray continuation byte and a surrogate's lead are each their own
    CHECK(save_bytes("stray", "\x80\xED\xA0", text_encoding::utf16_le, false) ==
          std::string("\xFF\xFE\xFD\xFF\xFD\xFF\xFD\xFF", 8));
}

TEST("text_file: save utf-16 surrogate pair")
{
    CHECK(save_bytes("spair", "\xF0\x9F\x98\x80", text_encoding::utf16_le, false) ==
          std::string("\xFF\xFE\x3D\xD8\x00\xDE", 6));
}

#ifndef _WIN32
TEST("text_file: ansi is windows-1252 off windows")
{
    const auto f = load_bytes("cp1252", "caf\xE9 \x80\x96");
    CHECK(f.encoding == text_encoding::ansi);
    CHECK(f.text == "caf\xC3\xA9 \xE2\x82\xAC\xE2\x80\x93"); // é, euro sign, en dash
    CHECK(save_bytes("s1252", "caf\xC3\xA9 \xE2\x82\xAC \xE4\xB8\xAD", text_encoding::ansi, false) ==
          "caf\xE9 \x80 ?"); // a character the code page lacks becomes '?'
}

TEST("text_file: save keeps the file's permissions")
{
    const temp_file f("mode");
    f.write("#!/bin/sh\n");
    fs::permissions(f.path, fs::perms::owner_all | fs::perms::group_read);
    text_file::save(f.path, {"#!/bin/sh\necho hi\n", {}}, text_encoding::utf8, false);
    CHECK((fs::status(f.path).permissions() & fs::perms::all) == (fs::perms::owner_all | fs::perms::group_read));
}

TEST("text_file: save through a link writes the file it points to")
{
    const temp_file f("link");
    f.write("old");
    const fs::path link = f.dir / "link.txt";
    fs::create_symlink(f.path, link);
    text_file::save(link, {"new", {}}, text_encoding::utf8, false);
    CHECK(fs::is_symlink(link));
    CHECK(f.read() == "new");
}

TEST("text_file: save refuses a read-only file")
{
    if (::geteuid() == 0)
    {
        return; // root may write anything
    }
    const temp_file f("readonly");
    f.write("old");
    fs::permissions(f.path, fs::perms::owner_read);
    bool threw = false;
    try
    {
        text_file::save(f.path, {"new", {}}, text_encoding::utf8, false);
    }
    catch (const std::exception&)
    {
        threw = true;
    }
    CHECK(threw);
    CHECK(f.read() == "old");
    fs::permissions(f.path, fs::perms::owner_all);
}
#endif
