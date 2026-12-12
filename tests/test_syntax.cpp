#include "syntax.h"
#include "test.h"
#include <filesystem>
#include <string>

using namespace simple_notepad;
namespace fs = std::filesystem;

TEST("syntax: finds languages by extension or name, ignoring case")
{
    CHECK(syntax::find("main.cpp") != nullptr);
    CHECK(syntax::find("dir/MAIN.CPP") == syntax::find("main.cpp"));
    CHECK(syntax::find("Makefile") != nullptr);
    CHECK(syntax::find("CMakeLists.txt") != nullptr);
    CHECK(syntax::find("notes.txt") == nullptr);
    CHECK(syntax::find("") == nullptr);
}

TEST("syntax: a name that isn't valid unicode doesn't throw")
{
#ifdef _WIN32
    const fs::path odd = std::wstring(L"caf") + wchar_t(0xD800) + L".py"; // a lone surrogate
#else
    const fs::path odd = std::string("caf\xE9.py"); // latin-1 bytes
#endif
    CHECK(syntax::find(odd) == syntax::find("x.py"));
    CHECK(syntax::find(odd) != nullptr);
}
