#include "text_file.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <memory>
#include <stdexcept>

namespace simple_notepad
{
    // ---------------------------------------------------------------- unicode

    constexpr char32_t REPLACEMENT = 0xFFFD;

    static void append_utf8(std::string& out, char32_t c)
    {
        if (c < 0x80)
        {
            out += static_cast<char>(c);
        }
        else if (c < 0x800)
        {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
        else
        {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }

    // decodes one code point at at and moves past it; a malformed sequence yields none and skips one byte
    static std::optional<char32_t> next_utf8(std::string_view s, size_t& at)
    {
        const auto byte = [&](size_t i) { return static_cast<unsigned char>(s[i]); };
        const unsigned char lead = byte(at);
        if (lead < 0x80)
        {
            ++at;
            return lead;
        }
        size_t extra = 0;
        char32_t c = 0;
        char32_t min = 0;
        if ((lead & 0xE0) == 0xC0)
        {
            extra = 1, c = lead & 0x1F, min = 0x80;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            extra = 2, c = lead & 0x0F, min = 0x800;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            extra = 3, c = lead & 0x07, min = 0x10000;
        }
        else
        {
            ++at;
            return std::nullopt;
        }
        if (at + extra >= s.size())
        {
            ++at;
            return std::nullopt; // cut off by the end of the text
        }
        for (size_t i = 1; i <= extra; ++i)
        {
            if ((byte(at + i) & 0xC0) != 0x80)
            {
                ++at;
                return std::nullopt;
            }
            c = (c << 6) | (byte(at + i) & 0x3F);
        }
        // overlong forms, utf-16 surrogates and values past unicode are all invalid
        if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        {
            ++at;
            return std::nullopt;
        }
        at += extra + 1;
        return c;
    }

    static bool is_valid_utf8(std::string_view bytes)
    {
        for (size_t at = 0; at < bytes.size();) // raw loop: next_utf8 advances at
        {
            if (static_cast<unsigned char>(bytes[at]) < 0x80)
            {
                ++at; // fast path for ascii, which is most of most files
                continue;
            }
            if (!next_utf8(bytes, at))
            {
                return false;
            }
        }
        return true;
    }

    static std::u16string utf8_to_utf16(std::string_view bytes)
    {
        std::u16string out;
        out.reserve(bytes.size());
        for (size_t at = 0; at < bytes.size();) // raw loop: next_utf8 advances at
        {
            const char32_t c = next_utf8(bytes, at).value_or(REPLACEMENT);
            if (c >= 0x10000)
            {
                out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
                out += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
            }
            else
            {
                out += static_cast<char16_t>(c);
            }
        }
        return out;
    }

    // units are read in the given byte order; an unpaired surrogate becomes the replacement character
    static std::string utf16_to_utf8(std::string_view bytes, bool big_endian)
    {
        const size_t units = bytes.size() / 2;
        const auto unit = [&](size_t i) -> char16_t {
            const auto a = static_cast<unsigned char>(bytes[i * 2]);
            const auto b = static_cast<unsigned char>(bytes[(i * 2) + 1]);
            return static_cast<char16_t>(big_endian ? ((a << 8) | b) : ((b << 8) | a));
        };
        std::string out;
        out.reserve(units * 3 / 2);
        for (size_t i = 0; i < units; ++i)
        {
            const char16_t u = unit(i);
            if (u >= 0xD800 && u <= 0xDBFF && i + 1 < units && unit(i + 1) >= 0xDC00 && unit(i + 1) <= 0xDFFF)
            {
                append_utf8(out, 0x10000 + ((static_cast<char32_t>(u) - 0xD800) << 10) + (unit(i + 1) - 0xDC00));
                ++i;
            }
            else
            {
                append_utf8(out, (u >= 0xD800 && u <= 0xDFFF) ? REPLACEMENT : u);
            }
        }
        if (bytes.size() % 2 != 0)
        {
            append_utf8(out, REPLACEMENT); // a truncated last unit shows up instead of vanishing
        }
        return out;
    }

    static std::string utf16_bytes(std::u16string_view text, bool big_endian)
    {
        std::string out(text.size() * 2, '\0');
        for (size_t i = 0; i < text.size(); ++i)
        {
            const auto hi = static_cast<char>(text[i] >> 8);
            const auto lo = static_cast<char>(text[i] & 0xFF);
            out[i * 2] = big_endian ? hi : lo;
            out[(i * 2) + 1] = big_endian ? lo : hi;
        }
        return out;
    }

    // ---------------------------------------------------------------- ansi

#ifdef _WIN32
    // the system code page, as notepad means it
    static std::string ansi_to_utf8(std::string_view bytes)
    {
        if (bytes.empty())
        {
            return {};
        }
        const int len = MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (len == 0)
        {
            throw std::runtime_error("The text is too large to convert"); // an empty result would lose it
        }
        std::u16string wide(static_cast<size_t>(len), u'\0');
        MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()),
                            reinterpret_cast<wchar_t*>(wide.data()), len);
        return utf16_to_utf8(utf16_bytes(wide, false), false);
    }

    static std::string utf8_to_ansi(std::string_view text)
    {
        const std::u16string wide = utf8_to_utf16(text);
        if (wide.empty())
        {
            return {};
        }
        const auto* data = reinterpret_cast<const wchar_t*>(wide.data());
        const int len =
            WideCharToMultiByte(CP_ACP, 0, data, static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (len == 0)
        {
            throw std::runtime_error("The text is too large to convert"); // an empty result would lose it
        }
        std::string out(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(CP_ACP, 0, data, static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
        return out;
    }
#else
    // no system code page to speak of here, so windows-1252, which is what most such files are.
    // 0x80-0x9F differ from latin-1; the five unassigned bytes map to the c1 controls, as windows does
    constexpr std::array<char16_t, 32> CP1252_HIGH{
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    };

    static std::string ansi_to_utf8(std::string_view bytes)
    {
        std::string out;
        out.reserve(bytes.size() + (bytes.size() / 8));
        for (const char ch : bytes)
        {
            const auto b = static_cast<unsigned char>(ch);
            append_utf8(out, b >= 0x80 && b < 0xA0 ? CP1252_HIGH[b - 0x80] : b);
        }
        return out;
    }

    static std::string utf8_to_ansi(std::string_view text)
    {
        std::string out;
        out.reserve(text.size());
        for (size_t at = 0; at < text.size();) // raw loop: next_utf8 advances at
        {
            const char32_t c = next_utf8(text, at).value_or(REPLACEMENT);
            if (c < 0x80 || (c >= 0xA0 && c <= 0xFF))
            {
                out += static_cast<char>(c);
                continue;
            }
            const auto* found = std::ranges::find(CP1252_HIGH, c);
            out += found != CP1252_HIGH.end() ? static_cast<char>(0x80 + (found - CP1252_HIGH.begin())) : '?';
        }
        return out;
    }
#endif

    // ---------------------------------------------------------------- files

    constexpr size_t MAX_IO_BYTES = 1U << 30; // one read or write call at most; windows takes a DWORD count
    constexpr size_t STAGE_BYTES = 1U << 20;  // text expanded per write when saving with crlf

    static std::runtime_error file_error(const char* what, const std::filesystem::path& path)
    {
        const std::u8string name = path.filename().u8string();
        return std::runtime_error(
            std::format("{} \"{}\"", what, std::string_view(reinterpret_cast<const char*>(name.data()), name.size())));
    }

#ifdef _WIN32
    using handle = std::unique_ptr<void, decltype(&CloseHandle)>;

    static std::uint64_t join(DWORD high, DWORD low)
    {
        return (static_cast<std::uint64_t>(high) << 32) | low;
    }

    // null instead of INVALID_HANDLE_VALUE, so the owner closes only real handles
    static handle owned(HANDLE h)
    {
        return {h == INVALID_HANDLE_VALUE ? nullptr : h, &CloseHandle};
    }

    // the whole file and its stamp; throws if it can't be read
    static std::string read_all(const std::filesystem::path& path, file_stamp& stamp)
    {
        // others may keep reading and writing it; a later change shows up in the stamp
        const handle in =
            owned(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (!in || GetFileInformationByHandle(in.get(), &info) == FALSE)
        {
            throw file_error("Cannot open", path);
        }
        stamp = {.write_time = join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime),
                 .size = join(info.nFileSizeHigh, info.nFileSizeLow)};
        // sized without zero-filling first, since ReadFile writes every byte kept; the callback must not throw
        bool read_ok = true;
        std::string bytes;
        bytes.resize_and_overwrite(static_cast<size_t>(stamp.size), [&](char* data, size_t size) {
            size_t read = 0;
            while (read < size) // raw loop: one ReadFile per gigabyte
            {
                DWORD got = 0;
                const auto want = static_cast<DWORD>(std::min(size - read, MAX_IO_BYTES));
                read_ok = ReadFile(in.get(), data + read, want, &got, nullptr) != FALSE;
                if (!read_ok || got == 0)
                {
                    break; // got 0: the file shrank since its size was read
                }
                read += got;
            }
            return read;
        });
        if (!read_ok)
        {
            throw file_error("Cannot read", path);
        }
        return bytes;
    }

    // a file being written beside its target, then swapped in for it
    class replacement
    {
      public:
        explicit replacement(const std::filesystem::path& temp)
            : out_(owned(
                  CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)))
        {
        }

        [[nodiscard]] bool is_open() const
        {
            return out_ != nullptr;
        }

        bool put(std::string_view bytes)
        {
            while (!bytes.empty()) // raw loop: one WriteFile per gigabyte
            {
                DWORD done = 0;
                if (WriteFile(out_.get(), bytes.data(), static_cast<DWORD>(std::min(bytes.size(), MAX_IO_BYTES)), &done,
                              nullptr) == FALSE)
                {
                    return false;
                }
                bytes.remove_prefix(done);
            }
            return true;
        }

        // on disk before the rename makes it the file, or a crash just after could leave it empty
        bool finish()
        {
            const bool ok = FlushFileBuffers(out_.get()) != FALSE;
            out_.reset();
            return ok;
        }

        static bool swap_in(const std::filesystem::path& temp, const std::filesystem::path& path)
        {
            return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        }

      private:
        handle out_;
    };

    std::optional<file_stamp> text_file::stamp_of(const std::filesystem::path& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) == FALSE)
        {
            return std::nullopt;
        }
        return file_stamp{.write_time = join(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime),
                          .size = join(data.nFileSizeHigh, data.nFileSizeLow)};
    }
#else
    struct fd_closer
    {
        int fd = -1;
        fd_closer(const fd_closer&) = delete;
        fd_closer& operator=(const fd_closer&) = delete;
        explicit fd_closer(int f) : fd(f)
        {
        }
        ~fd_closer()
        {
            close();
        }
        int close()
        {
            const int result = fd >= 0 ? ::close(fd) : 0;
            fd = -1;
            return result;
        }
    };

    static file_stamp stamp_from(const struct stat& st)
    {
#ifdef __APPLE__
        const timespec& t = st.st_mtimespec;
#else
        const timespec& t = st.st_mtim;
#endif
        return {.write_time =
                    (static_cast<std::uint64_t>(t.tv_sec) * 1'000'000'000U) + static_cast<std::uint64_t>(t.tv_nsec),
                .size = static_cast<std::uint64_t>(st.st_size)};
    }

    // the whole file and its stamp; throws if it can't be read
    static std::string read_all(const std::filesystem::path& path, file_stamp& stamp)
    {
        const fd_closer in(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
        struct stat st{};
        if (in.fd < 0 || ::fstat(in.fd, &st) != 0 || S_ISDIR(st.st_mode))
        {
            throw file_error("Cannot open", path);
        }
        stamp = stamp_from(st);
        // sized without zero-filling first, since read writes every byte kept; the callback must not throw
        bool read_ok = true;
        std::string bytes;
        bytes.resize_and_overwrite(static_cast<size_t>(stamp.size), [&](char* data, size_t size) {
            size_t read = 0;
            while (read < size) // raw loop: one read per gigabyte
            {
                const ssize_t got = ::read(in.fd, data + read, std::min(size - read, MAX_IO_BYTES));
                if (got < 0 && errno == EINTR)
                {
                    continue;
                }
                read_ok = got >= 0;
                if (got <= 0)
                {
                    break; // got 0: the file shrank since its size was read
                }
                read += static_cast<size_t>(got);
            }
            return read;
        });
        if (!read_ok)
        {
            throw file_error("Cannot read", path);
        }
        return bytes;
    }

    // a file being written beside its target, then swapped in for it
    class replacement
    {
      public:
        explicit replacement(const std::filesystem::path& temp)
            : out_(::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666))
        {
        }

        [[nodiscard]] bool is_open() const
        {
            return out_.fd >= 0;
        }

        bool put(std::string_view bytes)
        {
            while (!bytes.empty()) // raw loop: one write per gigabyte
            {
                const ssize_t done = ::write(out_.fd, bytes.data(), std::min(bytes.size(), MAX_IO_BYTES));
                if (done < 0 && errno == EINTR)
                {
                    continue;
                }
                if (done <= 0)
                {
                    return false;
                }
                bytes.remove_prefix(static_cast<size_t>(done));
            }
            return true;
        }

        // on disk before the rename makes it the file, or a crash just after could leave it empty
        bool finish()
        {
            const bool synced = ::fsync(out_.fd) == 0;
            return out_.close() == 0 && synced;
        }

        static bool swap_in(const std::filesystem::path& temp, const std::filesystem::path& path)
        {
            // the new file takes the old one's permissions, so an executable script stays executable
            struct stat st{};
            if (::stat(path.c_str(), &st) == 0)
            {
                ::chmod(temp.c_str(), st.st_mode & 07777);
            }
            return ::rename(temp.c_str(), path.c_str()) == 0;
        }

      private:
        fd_closer out_;
    };

    std::optional<file_stamp> text_file::stamp_of(const std::filesystem::path& path)
    {
        struct stat st{};
        if (::stat(path.c_str(), &st) != 0)
        {
            return std::nullopt;
        }
        return stamp_from(st);
    }
#endif

    // ---------------------------------------------------------------- text_file

    text_file text_file::load(const std::filesystem::path& path)
    {
        text_file file;
        file_stamp stamp;
        std::string bytes = read_all(path, stamp);
        file.stamp = stamp;
        const std::string_view view = bytes;
        if (view.starts_with("\xEF\xBB\xBF"))
        {
            file.encoding = text_encoding::utf8_bom;
            file.text = std::move(bytes); // moved, not copied: big files would briefly need twice the memory
            file.text.erase(0, 3);
        }
        else if (view.starts_with("\xFF\xFE") || view.starts_with("\xFE\xFF"))
        {
            file.encoding = view[0] == '\xFF' ? text_encoding::utf16_le : text_encoding::utf16_be;
            file.text = utf16_to_utf8(view.substr(2), file.encoding == text_encoding::utf16_be);
        }
        else if (is_valid_utf8(view))
        {
            file.text = std::move(bytes);
        }
        else
        {
            file.encoding = text_encoding::ansi;
            file.text = ansi_to_utf8(view);
        }

        // new files default to crlf; existing files keep whatever they used
        file.crlf = file.text.find('\n') == std::string::npos || file.text.find("\r\n") != std::string::npos;
        std::erase(file.text, '\r');
        return file;
    }

    // appends text, writing each '\n' as "\r\n" when crlf is set
    static void append_lines(std::string& out, std::string_view text, bool crlf)
    {
        if (!crlf)
        {
            out.append(text);
            return;
        }
        for (size_t from = 0;;) // raw loop: copies the stretches between newlines whole
        {
            const size_t newline = text.find('\n', from);
            out.append(text.substr(from, newline - from));
            if (newline == std::string_view::npos)
            {
                return;
            }
            out += "\r\n";
            from = newline + 1;
        }
    }

    // conversions need the text as one run, with its line breaks in their saved form
    static std::string joined_lines(std::array<std::string_view, 2> body, bool crlf)
    {
        std::string joined;
        joined.reserve(body[0].size() + body[1].size());
        append_lines(joined, body[0], crlf);
        append_lines(joined, body[1], crlf);
        return joined;
    }

    // utf-8 writes the runs as they are, expanding crlf through a small buffer, so a big file is never copied whole
    std::optional<file_stamp> text_file::save(const std::filesystem::path& path, std::array<std::string_view, 2> body,
                                              text_encoding encoding, bool crlf)
    {
        std::string_view prefix;
        std::string converted;
        switch (encoding)
        {
        case text_encoding::utf8:
            break;
        case text_encoding::utf8_bom:
            prefix = "\xEF\xBB\xBF";
            break;
        case text_encoding::ansi:
            converted = utf8_to_ansi(joined_lines(body, crlf));
            body = {converted, {}};
            crlf = false; // already expanded
            break;
        case text_encoding::utf16_le:
        case text_encoding::utf16_be: {
            const bool big_endian = encoding == text_encoding::utf16_be;
            converted = utf16_bytes(utf8_to_utf16(joined_lines(body, crlf)), big_endian);
            prefix = big_endian ? "\xFE\xFF" : "\xFF\xFE";
            body = {converted, {}};
            crlf = false; // already expanded
            break;
        }
        }

        // write to a temp file first so a failed save never truncates the original
        std::filesystem::path temp = path;
        temp += ".~tmp";
        replacement out(temp);
        if (!out.is_open())
        {
            throw file_error("Cannot write", path);
        }
        bool written = out.put(prefix);
        std::string staged;
        for (const std::string_view run : body)
        {
            if (!crlf)
            {
                written = written && out.put(run);
                continue;
            }
            for (size_t at = 0; written && at < run.size(); at += STAGE_BYTES) // raw loop: one staged chunk at a time
            {
                staged.clear();
                append_lines(staged, run.substr(at, STAGE_BYTES), true);
                written = out.put(staged);
            }
        }
        written = out.finish() && written;
        std::error_code ec;
        if (!written)
        {
            std::filesystem::remove(temp, ec);
            throw file_error("Cannot write", path);
        }
        if (!replacement::swap_in(temp, path))
        {
            std::filesystem::remove(temp, ec);
            throw file_error("Cannot replace", path);
        }
        return stamp_of(path);
    }

    const char* text_file::encoding_name(text_encoding encoding)
    {
        switch (encoding)
        {
        case text_encoding::utf8:
            return "UTF-8";
        case text_encoding::utf8_bom:
            return "UTF-8 BOM";
        case text_encoding::utf16_le:
            return "UTF-16 LE";
        case text_encoding::utf16_be:
            return "UTF-16 BE";
        case text_encoding::ansi:
            return "ANSI";
        }
        return "";
    }

    // wchar_t is a utf-16 unit on windows and a whole code point elsewhere
    std::string text_file::to_utf8(std::wstring_view wide)
    {
        if constexpr (sizeof(wchar_t) == 2)
        {
            return utf16_to_utf8(std::string_view(reinterpret_cast<const char*>(wide.data()), wide.size() * 2), false);
        }
        else
        {
            std::string out;
            out.reserve(wide.size());
            for (const wchar_t c : wide)
            {
                const auto cp = static_cast<char32_t>(c);
                append_utf8(out, cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) ? REPLACEMENT : cp);
            }
            return out;
        }
    }
} // namespace simple_notepad
