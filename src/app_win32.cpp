// the windows platform layer: a win32 window whose menu bar doubles as the title bar, drawn with direct3d 11
#include "app.h"
#include "app_internal.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windef.h>
#include <windowsx.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

namespace simple_notepad
{
    constexpr COLORREF WINDOW_BRUSH = RGB(31, 31, 31);

    // ---------------------------------------------------------------- lifetime

    int app::run(const std::filesystem::path& open_path)
    {
        ImGui_ImplWin32_EnableDpiAwareness();
        load_settings();

        const WNDCLASSEXW wc{
            .cbSize = sizeof(WNDCLASSEXW),
            .lpfnWndProc = window_proc,
            .hInstance = GetModuleHandleW(nullptr),
            .hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)), // id from res/app.rc.in
            .hCursor = LoadCursorW(nullptr, IDC_ARROW),
            .hbrBackground = CreateSolidBrush(WINDOW_BRUSH),
            .lpszClassName = L"simple_notepad",
        };
        RegisterClassExW(&wc);

        hwnd_ = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"Simple Notepad", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 960, 640, nullptr, nullptr, wc.hInstance, this);
        if (hwnd_ == nullptr)
        {
            MessageBoxW(nullptr, L"Could not create the window.", L"Simple Notepad", MB_ICONERROR);
            return 1;
        }

        // creation computes the frame before our caption-less layout applies
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        // the gpu driver takes ~200 ms to create a device, so show the empty window first; frames wait for ready_
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_); // paints the background brush now, as the loop is not pumping yet
        if (!open_path.empty())
        {
            // started first, so the file loads while the device is created
            // a relative argument would otherwise follow the working directory, which the file dialogs change
            std::error_code ec;
            const std::filesystem::path full = std::filesystem::absolute(open_path, ec);
            open(ec ? open_path : full);
        }
        if (!create_device())
        {
            MessageBoxW(nullptr, L"Could not create a Direct3D 11 device.", L"Simple Notepad", MB_ICONERROR);
            return 1;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        ImGui_ImplWin32_Init(hwnd_);
        ImGui_ImplDX11_Init(device_.Get(), context_.Get());

        load_fonts();

        set_dpi(ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd_));
        zoom_shown_ = settings_.zoom;
        update_title();
        ready_ = true;

        // event-driven loop: sleeps until input arrives, renders only while something changes
        while (running_)
        {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT)
                {
                    running_ = false;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            poll_io();
            if (!running_)
            {
                break;
            }
            const bool minimized = IsIconic(hwnd_) != FALSE;
            if (minimized || (frames_ <= 0 && !animating()))
            {
                // wake exactly when the caret blink flips
                const DWORD wait = (!minimized && focused_ && editor_.focused())
                                       ? static_cast<DWORD>(editor_.seconds_until_blink() * 1000.0) + 1
                                       : INFINITE;
                if (MsgWaitForMultipleObjects(0, nullptr, FALSE, wait, QS_ALLINPUT) == WAIT_TIMEOUT)
                {
                    frames_ = 1;
                }
                continue;
            }
            frame();
            --frames_;
        }

        if (saving_)
        {
            saving_->then = action::none; // the app is closing; only the write itself must finish
            finish_save();
        }
        save_settings();
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        target_.Reset();
        if (frame_ready_ != nullptr)
        {
            CloseHandle(frame_ready_);
        }
        swap_chain_.Reset();
        context_.Reset();
        device_.Reset();
        DestroyWindow(hwnd_);
        DeleteObject(wc.hbrBackground);
        return 0;
    }

    bool app::create_device()
    {
        constexpr std::array levels{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
        const auto create = [&](D3D_DRIVER_TYPE type) {
            return D3D11CreateDevice(nullptr, type, nullptr, 0, levels.data(), static_cast<UINT>(levels.size()),
                                     D3D11_SDK_VERSION, &device_, nullptr, &context_);
        };
        if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE)) && FAILED(create(D3D_DRIVER_TYPE_WARP)))
        {
            return false;
        }
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
        if (FAILED(device_.As(&dxgi_device)) || FAILED(dxgi_device->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
        {
            return false;
        }
        const DXGI_SWAP_CHAIN_DESC1 sd{
            .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
            .SampleDesc = {.Count = 1},
            .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
            .BufferCount = 2,
            .Scaling = DXGI_SCALING_NONE, // shown unstretched from the top left, so buffers may outsize the window
            .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
            .Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT,
        };
        if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sd, nullptr, nullptr, &swap_chain_)))
        {
            return false;
        }
        factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER); // a text editor has no exclusive fullscreen
        create_target();
        // the loop sleeps on this handle until the gpu can take a frame, instead of blocking inside present
        Microsoft::WRL::ComPtr<IDXGISwapChain2> chain2;
        if (SUCCEEDED(swap_chain_.As(&chain2)))
        {
            chain2->SetMaximumFrameLatency(1);
            frame_ready_ = chain2->GetFrameLatencyWaitableObject();
        }
        return true;
    }

    void app::create_target()
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> back;
        swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back));
        device_->CreateRenderTargetView(back.Get(), nullptr, &target_);
    }

    void app::resize(UINT width, UINT height)
    {
        if (!swap_chain_ || width == 0 || height == 0)
        {
            return;
        }
        DXGI_SWAP_CHAIN_DESC1 buffers{};
        swap_chain_->GetDesc1(&buffers);
        // a drag keeps roomy buffers and draws in their top left, as reallocating costs more than a frame
        if (sizing_)
        {
            if (width <= buffers.Width && height <= buffers.Height)
            {
                return;
            }
            MONITORINFO monitor{.cbSize = sizeof(MONITORINFO)};
            GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
            // half again over the window, so growing past the monitor still reallocates only now and then
            width = std::max(
                {width + (width / 2), buffers.Width, static_cast<UINT>(monitor.rcWork.right - monitor.rcWork.left)});
            height = std::max(
                {height + (height / 2), buffers.Height, static_cast<UINT>(monitor.rcWork.bottom - monitor.rcWork.top)});
        }
        else if (width == buffers.Width && height == buffers.Height)
        {
            return;
        }
        presented_.clear(); // new buffers start undefined
        target_.Reset();
        swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN,
                                   DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
        create_target();
    }

    // ---------------------------------------------------------------- win32

    LRESULT CALLBACK app::window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
    {
        if (msg == WM_NCCREATE)
        {
            auto* created = static_cast<app*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            created->hwnd_ = hwnd; // handle_message needs it before CreateWindowExW returns
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        }
        auto* self = reinterpret_cast<app*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return self != nullptr ? self->handle_message(msg, wparam, lparam) : DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    LRESULT app::handle_message(UINT msg, WPARAM wparam, LPARAM lparam)
    {
        frames_ = 2; // one to react, one for imgui to settle hover/focus changes
        switch (msg)
        {
        case WM_KEYDOWN:
            // after a find, enter keeps jumping to the next match instead of replacing the selection
            if (wparam == VK_RETURN && find_cycling_)
            {
                find_next(GetKeyState(VK_SHIFT) < 0);
                return 0;
            }
            if (wparam != VK_F3 && wparam != VK_SHIFT)
            {
                find_cycling_ = false;
            }
            break;
        case WM_CHAR:
            if (wparam == '\r' && find_cycling_)
            {
                return 0;
            }
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            find_cycling_ = false;
            break;
        case WM_MOUSEWHEEL:
            if (GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL)
            {
                set_zoom(settings_.zoom + (GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? 0.1f : -0.1f));
                return 0;
            }
            break;
        default:
            break;
        }

        if (ImGui::GetCurrentContext() != nullptr && ImGui_ImplWin32_WndProcHandler(hwnd_, msg, wparam, lparam))
        {
            return 1;
        }

        switch (msg)
        {
        case WM_ENTERSIZEMOVE:
        case WM_EXITSIZEMOVE:
            sizing_ = msg == WM_ENTERSIZEMOVE; // rewrapping a big file every frame of a drag would stall it
            if (!sizing_)
            {
                RECT client{};
                GetClientRect(hwnd_, &client);
                resize(static_cast<UINT>(client.right), static_cast<UINT>(client.bottom)); // frees the drag's slack
                if (ready_ && !in_frame_)
                {
                    frame(); // the exact buffers start undefined
                }
            }
            return 0;
        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED)
            {
                resize(LOWORD(lparam), HIWORD(lparam));
                // draw during the modal resize loop so the window never shows stale or stretched content
                if (ready_ && !in_frame_)
                {
                    frame();
                }
            }
            return 0;
        case WM_NCCALCSIZE:
            if (wparam != FALSE)
            {
                // keep the standard side and bottom frames (resize edges, shadow) but take over the caption strip
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
                const LONG top = params->rgrc[0].top;
                DefWindowProcW(hwnd_, msg, wparam, lparam);
                params->rgrc[0].top = top;
                if (IsZoomed(hwnd_) != FALSE)
                {
                    // a maximized window hangs its frame off-screen; keep the menu bar on it
                    const UINT dpi = GetDpiForWindow(hwnd_);
                    params->rgrc[0].top +=
                        GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                }
                return 0;
            }
            break;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / USER_DEFAULT_SCREEN_DPI;
            info->ptMinTrackSize = {.x = static_cast<LONG>(MIN_WINDOW_WIDTH * scale),
                                    .y = static_cast<LONG>(MIN_WINDOW_HEIGHT * scale)};
            return 0;
        }
        case WM_NCHITTEST: {
            const LRESULT hit = DefWindowProcW(hwnd_, msg, wparam, lparam);
            return hit == HTCLIENT ? hit_test(lparam) : hit;
        }
        case WM_NCRBUTTONUP: {
            // right-clicking the title opens our menu; the rest of the caption keeps the system menu
            POINT p{.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)};
            ScreenToClient(hwnd_, &p);
            if (wparam == HTCAPTION && title_.contains(static_cast<float>(p.x), static_cast<float>(p.y)))
            {
                title_menu_ = true;
                return 0;
            }
            break;
        }
        case WM_ACTIVATE:
            focused_ = LOWORD(wparam) != WA_INACTIVE;
            if (focused_)
            {
                check_disk();
            }
            break;
        case WM_DPICHANGED: {
            set_dpi(static_cast<float>(HIWORD(wparam)) / USER_DEFAULT_SCREEN_DPI);
            const auto* rect = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd_, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_DROPFILES: {
            auto* const drop = reinterpret_cast<HDROP>(wparam);
            std::wstring file(DragQueryFileW(drop, 0, nullptr, 0) + 1, L'\0');
            file.resize(DragQueryFileW(drop, 0, file.data(), static_cast<UINT>(file.size())));
            DragFinish(drop);
            dropped_path_ = std::filesystem::path(std::move(file));
            request(action::open_dropped);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0) == SC_KEYMENU) // no alt-menu beep
            {
                return 0;
            }
            break;
        case WM_CLOSE:
            request(action::exit);
            return 0;
        case WM_DESTROY:
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }

    LRESULT app::hit_test(LPARAM lparam) const
    {
        POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ScreenToClient(hwnd_, &p);
        // the caption strip is gone, so the top resize edge lives inside the client area
        const UINT dpi = GetDpiForWindow(hwnd_);
        const int border = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        if (IsZoomed(hwnd_) == FALSE && p.y < border)
        {
            return HTTOP;
        }
        const bool popup = ImGui::GetCurrentContext() != nullptr &&
                           ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        return !popup && caption_.contains(static_cast<float>(p.x), static_cast<float>(p.y)) ? HTCAPTION : HTCLIENT;
    }

    // ---------------------------------------------------------------- platform services

    void app::load_fonts()
    {
        // system fonts keep the exe tiny
        std::wstring windows_dir(MAX_PATH, L'\0');
        windows_dir.resize(GetWindowsDirectoryW(windows_dir.data(), MAX_PATH));
        const std::filesystem::path fonts = std::filesystem::path(windows_dir) / L"Fonts";
        add_fonts({.path = fonts / L"segoeui.ttf"}, {.path = fonts / L"consola.ttf"});
    }

    void app::new_backend_frame()
    {
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
    }

    void app::present()
    {
        if (frame_ready_ != nullptr)
        {
            WaitForSingleObjectEx(frame_ready_, 1000, TRUE);
        }
        context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
        context_->ClearRenderTargetView(target_.Get(), &CLEAR_COLOR.x);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swap_chain_->Present(1, 0);
        // caps the frame rate when the driver forces vsync off and ignores the sync interval
        DwmFlush();
    }

    void app::wait_for_vblank()
    {
        DwmFlush();
    }

    std::function<void()> app::waker() const
    {
        return [hwnd = hwnd_] { PostMessageW(hwnd, WM_APP, 0, 0); };
    }

    bool app::custom_frame() const
    {
        return true;
    }

    bool app::is_maximized() const
    {
        return IsZoomed(hwnd_) != FALSE;
    }

    void app::minimize_window()
    {
        ShowWindow(hwnd_, SW_MINIMIZE);
    }

    void app::toggle_maximize()
    {
        ShowWindow(hwnd_, is_maximized() ? SW_RESTORE : SW_MAXIMIZE);
    }

    // lenient: invalid bytes (such as an error message in the ansi code page) become U+FFFD instead of throwing
    static std::wstring to_wide(const std::string& utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>(std::max(len, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
        return out;
    }

    void app::set_window_title(const std::string& title)
    {
        SetWindowTextW(hwnd_, to_wide(title).c_str());
    }

    void app::message_box(const std::string& title, const std::string& text, bool error)
    {
        MessageBoxW(hwnd_, to_wide(text).c_str(), to_wide(title).c_str(), error ? MB_ICONERROR : MB_ICONWARNING);
    }

    // ---------------------------------------------------------------- persistence

    std::filesystem::path app::settings_path()
    {
        std::wstring appdata(MAX_PATH, L'\0');
        appdata.resize(GetEnvironmentVariableW(L"APPDATA", appdata.data(), MAX_PATH));
        return appdata.empty() ? std::filesystem::path() : std::filesystem::path(appdata) / L"simple_notepad.ini";
    }

    std::optional<std::filesystem::path> app::file_dialog(bool save, const std::filesystem::path& initial)
    {
        std::wstring buffer = initial.wstring();
        buffer.resize(32768, L'\0');
        OPENFILENAMEW ofn{.lStructSize = sizeof(OPENFILENAMEW)};
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"Text Documents (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
        ofn.nFilterIndex = 2;
        ofn.lpstrFile = buffer.data();
        ofn.nMaxFile = static_cast<DWORD>(buffer.size());
        ofn.lpstrDefExt = L"txt";
        ofn.Flags =
            OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
        if (!ok)
        {
            return std::nullopt;
        }
        return std::filesystem::path(buffer.c_str());
    }
} // namespace simple_notepad
