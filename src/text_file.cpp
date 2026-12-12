#include "text_file.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <memory>
#include <simdutf.h>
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

    // decodes one code point at at and moves past it. a malformed sequence yields none and skips its maximal
    // subpart (the lead and the continuation bytes that still fit), so it becomes one replacement character, as
    // windows and browsers do
    static std::optional<char32_t> next_utf8(std::string_view s, size_t& at)
    {
        const auto lead = static_cast<unsigned char>(s[at++]);
        if (lead < 0x80)
        {
            return lead;
        }
        size_t extra = 0;
        char32_t c = 0;
        // the second byte's range rules out overlong forms, utf-16 surrogates and values past U+10FFFF
        unsigned char low = 0x80;
        unsigned char high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF)
        {
            extra = 1, c = lead & 0x1F;
        }
        else if (lead >= 0xE0 && lead <= 0xEF)
        {
            extra = 2, c = lead & 0x0F;
            low = lead == 0xE0 ? 0xA0 : 0x80;
            high = lead == 0xED ? 0x9F : 0xBF;
        }
        else if (lead >= 0xF0 && lead <= 0xF4)
        {
            extra = 3, c = lead & 0x07;
            low = lead == 0xF0 ? 0x90 : 0x80;
            high = lead == 0xF4 ? 0x8F : 0xBF;
        }
        else
        {
            return std::nullopt; // a stray continuation byte or a byte that never starts a sequence
        }
        for (size_t i = 0; i < extra; ++i)
        {
            if (at >= s.size())
            {
                return std::nullopt; // cut off by the end of the text
            }
            const auto next = static_cast<unsigned char>(s[at]);
            if (next < low || next > high)
            {
                return std::nullopt; // the bytes so far are skipped; this one starts afresh
            }
            c = (c << 6) | (next & 0x3F);
            ++at;
            low = 0x80;
            high = 0xBF;
        }
        return c;
    }

    // simdutf does the bulk work; the scalar helpers above only repair malformed text and handle windows-1252

    static bool is_valid_utf8(std::string_view bytes)
    {
        return simdutf::validate_utf8(bytes.data(), bytes.size());
    }

    // how many bytes from the start are ascii
    static size_t ascii_run(std::string_view bytes)
    {
        const simdutf::result r = simdutf::validate_ascii_with_errors(bytes.data(), bytes.size());
        return r.error == simdutf::error_code::SUCCESS ? bytes.size() : r.count;
    }

    // utf-16 bytes in the given order to utf-8; an unpaired surrogate becomes the replacement character
    static std::string utf16_to_utf8(std::string_view bytes, bool big_endian)
    {
        std::u16string units(bytes.size() / 2, u'\0');
        std::memcpy(units.data(), bytes.data(), units.size() * 2); // aligned, as simdutf needs
        const bool truncated = bytes.size() % 2 != 0;
        if (big_endian)
        {
            simdutf::to_well_formed_utf16be(units.data(), units.size(), units.data());
        }
        else
        {
            simdutf::to_well_formed_utf16le(units.data(), units.size(), units.data());
        }
        const size_t length = big_endian ? simdutf::utf8_length_from_utf16be(units.data(), units.size())
                                         : simdutf::utf8_length_from_utf16le(units.data(), units.size());
        std::string out;
        out.resize_and_overwrite(length + (truncated ? 3 : 0), [&](char* data, size_t) {
            size_t written = big_endian ? simdutf::convert_valid_utf16be_to_utf8(units.data(), units.size(), data)
                                        : simdutf::convert_valid_utf16le_to_utf8(units.data(), units.size(), data);
            if (truncated)
            {
                std::memcpy(data + written, "\xEF\xBF\xBD", 3); // a cut-off last unit shows up instead of vanishing
                written += 3;
            }
            return written;
        });
        return out;
    }

    // utf-8 to utf-16 units whose bytes are in the given order; malformed bytes become the replacement character
    static std::u16string utf8_to_utf16(std::string_view text, bool big_endian)
    {
        std::string repaired;
        if (!is_valid_utf8(text))
        {
            repaired.reserve(text.size());
            for (size_t at = 0; at < text.size();) // raw loop: next_utf8 advances at
            {
                append_utf8(repaired, next_utf8(text, at).value_or(REPLACEMENT));
            }
            text = repaired;
        }
        std::u16string units(simdutf::utf16_length_from_utf8(text.data(), text.size()), u'\0');
        units.resize(big_endian ? simdutf::convert_valid_utf8_to_utf16be(text.data(), text.size(), units.data())
                                : simdutf::convert_valid_utf8_to_utf16le(text.data(), text.size(), units.data()));
        return units;
    }

    // ---------------------------------------------------------------- ansi

#ifdef _WIN32
    static std::wstring to_wide(std::string_view bytes, UINT code_page)
    {
        if (bytes.empty())
        {
            return {};
        }
        const int len = MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (len == 0)
        {
            throw std::runtime_error("The text is too large to convert"); // an empty result would lose it
        }
        std::wstring out(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), len);
        return out;
    }

    static std::string from_wide(std::wstring_view wide, UINT code_page)
    {
        if (wide.empty())
        {
            return {};
        }
        const int len =
            WideCharToMultiByte(code_page, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        if (len == 0)
        {
            throw std::runtime_error("The text is too large to convert"); // an empty result would lose it
        }
        std::string out(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(code_page, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr,
                            nullptr);
        return out;
    }

    // between code pages that all keep ascii as it is: a leading ascii run is copied as it is, which is most of a
    // typical file, and only the rest goes through windows' converters
    static std::string recode(std::string_view text, UINT from, UINT to)
    {
        const size_t run = ascii_run(text);
        const std::string rest = from_wide(to_wide(text.substr(run), from), to);
        std::string out;
        out.reserve(run + rest.size());
        out.append(text.substr(0, run)).append(rest);
        return out;
    }

    // the system code page, as notepad means it
    static std::string ansi_to_utf8(std::string_view bytes)
    {
        return recode(bytes, CP_ACP, CP_UTF8);
    }

    // characters the code page lacks become its default character; malformed utf-8 becomes U+FFFD first
    static std::string utf8_to_ansi(std::string_view text)
    {
        return recode(text, CP_UTF8, CP_ACP);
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
        for (size_t at = 0; at < bytes.size();) // raw loop: ascii runs are copied whole
        {
            const size_t run = ascii_run(bytes.substr(at));
            out.append(bytes.substr(at, run));
            at += run;
            if (at < bytes.size())
            {
                const auto b = static_cast<unsigned char>(bytes[at++]);
                append_utf8(out, b < 0xA0 ? CP1252_HIGH[b - 0x80] : b);
            }
        }
        return out;
    }

    static std::string utf8_to_ansi(std::string_view text)
    {
        std::string out;
        out.reserve(text.size());
        for (size_t at = 0; at < text.size();) // raw loop: ascii runs are copied whole, next_utf8 advances at
        {
            const size_t run = ascii_run(text.substr(at));
            out.append(text.substr(at, run));
            at += run;
            if (at == text.size())
            {
                break;
            }
            const char32_t c = next_utf8(text, at).value_or(REPLACEMENT);
            if (c < 0x80 || (c >= 0xA0 && c <= 0xFF))
            {
                out += static_cast<char>(c);
                continue;
            }
            const auto found = std::ranges::find(CP1252_HIGH, c);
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
        // never u8string, which throws on a name that isn't valid unicode, as the error would then hide the real one
#ifdef _WIN32
        const std::string name = text_file::to_utf8(path.filename().wstring()); // lenient about lone surrogates
#else
        const std::string name = path.filename().string(); // the raw bytes
#endif
        return std::runtime_error(std::format("{} \"{}\"", what, name));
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
            struct stat st{};
            if (::stat(path.c_str(), &st) == 0)
            {
                // a read-only file stays unwritten, as windows refuses to replace one
                if (::access(path.c_str(), W_OK) != 0)
                {
                    return false;
                }
                // the new file takes the old one's owner where allowed and its permissions, so an executable
                // script stays executable; owner first, as chown can clear the setuid bits
                [[maybe_unused]] const int owned = ::chown(temp.c_str(), st.st_uid, st.st_gid);
                ::chmod(temp.c_str(), st.st_mode & 07777);
            }
            if (::rename(temp.c_str(), path.c_str()) != 0)
            {
                return false;
            }
            // the rename itself is on disk only once its folder is
            const std::filesystem::path parent = path.has_parent_path() ? path.parent_path() : ".";
            const fd_closer dir(::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
            if (dir.fd >= 0)
            {
                ::fsync(dir.fd);
            }
            return true;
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
        // most files have no '\r' at all, and finding that out is far quicker than a pass that removes them
        if (const size_t cr = file.text.find('\r'); cr != std::string::npos)
        {
            file.text.erase(std::remove(file.text.begin() + static_cast<std::ptrdiff_t>(cr), file.text.end(), '\r'),
                            file.text.end());
        }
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
        std::u16string units;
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
            // written straight from the units, as their bytes are already in file order
            units = utf8_to_utf16(joined_lines(body, crlf), big_endian);
            prefix = big_endian ? "\xFE\xFF" : "\xFF\xFE";
            body = {std::string_view(reinterpret_cast<const char*>(units.data()), units.size() * 2), {}};
            crlf = false; // already expanded
            break;
        }
        }

        // a link stays a link: the file it points to is the one replaced
        std::error_code ec;
        std::filesystem::path target = path;
        if (std::filesystem::is_symlink(path, ec))
        {
            if (std::filesystem::path real = std::filesystem::canonical(path, ec); !ec)
            {
                target = std::move(real);
            }
        }

        // write to a temp file first so a failed save never truncates the original
        std::filesystem::path temp = target;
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
        if (!written)
        {
            std::filesystem::remove(temp, ec);
            throw file_error("Cannot write", path);
        }
        if (!replacement::swap_in(temp, target))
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
