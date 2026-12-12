#include "app.h"
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::filesystem::path path = (argv != nullptr && argc > 1) ? argv[1] : L"";
    LocalFree(argv);
    return simple_notepad::app().run(path);
}
#else
int main(int argc, char** argv)
{
    return simple_notepad::app().run(argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path());
}
#endif
