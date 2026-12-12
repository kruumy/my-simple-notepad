// the linux and macos platform layer: an SDL3 window drawn through SDL_GPU, which is vulkan on linux and metal on
// macos. linux draws its own title bar like windows does; macos keeps the system one, with its traffic lights
#include "app.h"
#include "app_internal.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <cstdlib>
#include <initializer_list>
#include <mutex>
#include <system_error>
#include <utility>
#ifdef HAVE_APP_ICON_PNG
#include "app_icon_png.h"
#endif
#ifdef __linux__
#include <fontconfig/fontconfig.h>
#endif

namespace simple_notepad
{
#ifdef __APPLE__
    constexpr bool CUSTOM_FRAME = false;
    constexpr SDL_Keymod ZOOM_MOD = SDL_KMOD_GUI; // cmd, as ctrl+wheel is the system's screen zoom
#else
    constexpr bool CUSTOM_FRAME = true;
    constexpr SDL_Keymod ZOOM_MOD = SDL_KMOD_CTRL;
#endif
    constexpr float RESIZE_BORDER = 3.0f; // unscaled; the edge of a self-drawn frame that resizes the window

    // workers outlive the loop, as they are detached; once SDL is gone their wake-ups must not touch it
    struct sdl_lifetime
    {
        std::mutex lock;
        bool alive = false;
    };

    static sdl_lifetime& sdl_state()
    {
        static sdl_lifetime state;
        return state;
    }

    static void push_wake()
    {
        sdl_lifetime& state = sdl_state();
        const std::scoped_lock guard(state.lock);
        if (state.alive)
        {
            SDL_Event event{};
            event.type = SDL_EVENT_USER;
            SDL_PushEvent(&event);
        }
    }

    static void quit_sdl()
    {
        {
            sdl_lifetime& state = sdl_state();
            const std::scoped_lock guard(state.lock);
            state.alive = false;
        }
        SDL_Quit();
    }

    // static members of a friend, so SDL's c callbacks can reach the app's private members
    struct sdl_callbacks
    {
        static SDL_HitTestResult hit_test(SDL_Window*, const SDL_Point* point, void* data)
        {
            return static_cast<SDL_HitTestResult>(
                static_cast<const app*>(data)->hit_test(static_cast<float>(point->x), static_cast<float>(point->y)));
        }

        // macos blocks the event loop during a live resize but still reports exposes here; draw so the window
        // never shows stale or stretched content. watches run on whichever thread pushed the event
        static bool live_resize(void* data, SDL_Event* event)
        {
            auto* self = static_cast<app*>(data);
            if (event->type == SDL_EVENT_WINDOW_EXPOSED && event->window.data1 == 1 && SDL_IsMainThread() &&
                self->ready_ && !self->in_frame_)
            {
                self->frame();
            }
            return true;
        }
    };

    // ---------------------------------------------------------------- lifetime

    int app::run(const std::filesystem::path& open_path)
    {
        // the id is the wayland app id and x11 window class, which the desktop entry of the same name matches
        SDL_SetAppMetadata("Simple Notepad", APP_VERSION, APP_ID);
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0"); // closing asks about unsaved changes first
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Simple Notepad", SDL_GetError(), nullptr);
            return 1;
        }
        {
            sdl_lifetime& state = sdl_state();
            const std::scoped_lock guard(state.lock);
            state.alive = true;
        }
        load_settings();

        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
        if (CUSTOM_FRAME)
        {
            flags |= SDL_WINDOW_BORDERLESS;
        }
        window_ = SDL_CreateWindow("Simple Notepad", 960, 640, flags);
        if (window_ == nullptr)
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Simple Notepad", "Could not create the window.", nullptr);
            quit_sdl();
            return 1;
        }
        // sizes are in window units, which are pixels on x11 and points on macos and wayland
        const float scale = ui_scale();
        SDL_SetWindowSize(window_, static_cast<int>(960 * scale), static_cast<int>(640 * scale));
        SDL_SetWindowMinimumSize(window_, static_cast<int>(MIN_WINDOW_WIDTH * scale),
                                 static_cast<int>(MIN_WINDOW_HEIGHT * scale));
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        if (CUSTOM_FRAME)
        {
            SDL_SetWindowHitTest(window_, sdl_callbacks::hit_test, this);
        }
#ifdef HAVE_APP_ICON_PNG
        // x11 shows this in the taskbar and alt-tab; wayland takes the desktop entry's icon instead
        if (SDL_Surface* icon = SDL_LoadPNG_IO(SDL_IOFromConstMem(APP_ICON_PNG, sizeof(APP_ICON_PNG)), true))
        {
            SDL_SetWindowIcon(window_, icon);
            SDL_DestroySurface(icon);
        }
#endif
        SDL_ShowWindow(window_);
        if (!open_path.empty())
        {
            // started first, so the file loads while the device is created
            // a relative argument would otherwise follow the working directory
            std::error_code ec;
            const std::filesystem::path full = std::filesystem::absolute(open_path, ec);
            open(ec ? open_path : full);
        }

        gpu_ = SDL_CreateGPUDevice(
            SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB, false, nullptr);
        if (gpu_ == nullptr || !SDL_ClaimWindowForGPUDevice(gpu_, window_))
        {
#ifdef __APPLE__
            const char* needs = "Simple Notepad needs a GPU that supports Metal.";
#else
            const char* needs = "Simple Notepad needs a GPU driver that supports Vulkan.";
#endif
            message_box("Simple Notepad", std::string(needs) + "\n\n" + SDL_GetError(), true);
            if (gpu_ != nullptr)
            {
                SDL_DestroyGPUDevice(gpu_);
            }
            SDL_DestroyWindow(window_);
            quit_sdl();
            return 1;
        }
        // like the windows build's frame latency of one: input shows up in the very next frame shown
        SDL_SetGPUSwapchainParameters(gpu_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
        SDL_SetGPUAllowedFramesInFlight(gpu_, 1);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        ImGui_ImplSDL3_InitForSDLGPU(window_);
        ImGui_ImplSDLGPU3_InitInfo init{};
        init.Device = gpu_;
        init.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_, window_);
        init.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        init.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
        init.PresentMode = SDL_GPU_PRESENTMODE_VSYNC;
        ImGui_ImplSDLGPU3_Init(&init);
        load_fonts();

        set_dpi(ui_scale());
        zoom_shown_ = settings_.zoom;
        update_title();
        ready_ = true;
        SDL_AddEventWatch(sdl_callbacks::live_resize, this);

        // event-driven loop: sleeps until input arrives, renders only while something changes
        while (running_)
        {
            SDL_Event event;
            while (SDL_PollEvent(&event))
            {
                handle_event(event);
            }
            poll_io();
            if (deferred_drop_)
            {
                dropped_path_ = *std::exchange(deferred_drop_, std::nullopt);
                request(action::open_dropped);
            }
            if (!running_)
            {
                break;
            }
            const bool minimized = (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
            if (minimized || (frames_ <= 0 && !animating()))
            {
                // wake exactly when the caret blink flips
                const Sint32 wait = (!minimized && focused_ && editor_.focused())
                                        ? static_cast<Sint32>(editor_.seconds_until_blink() * 1000.0) + 1
                                        : -1;
                if (SDL_WaitEventTimeout(&event, wait))
                {
                    handle_event(event);
                }
                else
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
        SDL_RemoveEventWatch(sdl_callbacks::live_resize, this);
        SDL_WaitForGPUIdle(gpu_);
        ImGui_ImplSDL3_Shutdown();
        ImGui_ImplSDLGPU3_Shutdown();
        ImGui::DestroyContext();
        SDL_ReleaseWindowFromGPUDevice(gpu_, window_);
        SDL_DestroyGPUDevice(gpu_);
        SDL_DestroyWindow(window_);
        quit_sdl();
        return 0;
    }

    // the ui's scale over its unscaled size, apart from the pixel density the fonts already render at
    float app::ui_scale() const
    {
        const float density = SDL_GetWindowPixelDensity(window_);
        const float scale = SDL_GetWindowDisplayScale(window_) / (density > 0.0f ? density : 1.0f);
        return scale > 0.0f ? scale : 1.0f;
    }

    // ---------------------------------------------------------------- events

    void app::handle_event(const SDL_Event& event)
    {
        frames_ = 2; // one to react, one for imgui to settle hover/focus changes
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
            // after a find, enter keeps jumping to the next match instead of replacing the selection
            if ((event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) && find_cycling_)
            {
                find_next((event.key.mod & SDL_KMOD_SHIFT) != 0);
                return;
            }
            if (event.key.key != SDLK_F3 && event.key.key != SDLK_LSHIFT && event.key.key != SDLK_RSHIFT)
            {
                find_cycling_ = false;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            find_cycling_ = false;
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if ((SDL_GetModState() & ZOOM_MOD) != 0)
            {
                // one step per whole wheel tick: trackpads and high-resolution wheels send many small fractions
                if (event.wheel.integer_y != 0)
                {
                    set_zoom(settings_.zoom + (event.wheel.integer_y > 0 ? 0.1f : -0.1f));
                }
                return;
            }
            break;
        default:
            break;
        }

        ImGui_ImplSDL3_ProcessEvent(&event);

        switch (event.type)
        {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            request(action::exit);
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            focused_ = true;
            check_disk();
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            focused_ = false;
            break;
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
            const float scale = ui_scale();
            set_dpi(scale);
            SDL_SetWindowMinimumSize(window_, static_cast<int>(MIN_WINDOW_WIDTH * scale),
                                     static_cast<int>(MIN_WINDOW_HEIGHT * scale));
            break;
        }
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_EXPOSED:
            presented_.clear(); // the swapchain's images may no longer hold the last frame
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            // right-clicking the title opens our menu
            if (CUSTOM_FRAME && event.button.button == SDL_BUTTON_RIGHT &&
                title_.contains(event.button.x, event.button.y))
            {
                title_menu_ = true;
            }
            break;
        case SDL_EVENT_DROP_FILE:
            if (event.drop.data != nullptr)
            {
                const std::string_view utf8 = event.drop.data;
                dropped_path_ = std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
                request(action::open_dropped);
            }
            break;
        default:
            break;
        }
    }

    int app::hit_test(float x, float y) const
    {
        int width = 0;
        int height = 0;
        SDL_GetWindowSize(window_, &width, &height);
        const auto w = static_cast<float>(width);
        const auto h = static_cast<float>(height);
        // the frame is our own, so are its resize edges
        if ((SDL_GetWindowFlags(window_) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) == 0)
        {
            const float border = RESIZE_BORDER * dpi_scale_;
            const bool left = x < border;
            const bool right = x >= w - border;
            const bool top = y < border;
            const bool bottom = y >= h - border;
            if (top)
            {
                return left ? SDL_HITTEST_RESIZE_TOPLEFT : right ? SDL_HITTEST_RESIZE_TOPRIGHT : SDL_HITTEST_RESIZE_TOP;
            }
            if (bottom)
            {
                return left    ? SDL_HITTEST_RESIZE_BOTTOMLEFT
                       : right ? SDL_HITTEST_RESIZE_BOTTOMRIGHT
                               : SDL_HITTEST_RESIZE_BOTTOM;
            }
            if (left || right)
            {
                return left ? SDL_HITTEST_RESIZE_LEFT : SDL_HITTEST_RESIZE_RIGHT;
            }
        }
        const bool popup = ImGui::GetCurrentContext() != nullptr &&
                           ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        return !popup && caption_.contains(x, y) ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
    }

    // ---------------------------------------------------------------- drawing

    void app::new_backend_frame()
    {
        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
    }

    void app::present()
    {
        ImDrawData* draw_data = ImGui::GetDrawData();
        if (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f)
        {
            presented_.clear(); // nothing to show; an acquired image would be presented undrawn
            return;
        }
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(gpu_);
        if (commands == nullptr)
        {
            presented_.clear();
            return;
        }
        // waits until the gpu can take another frame, like the windows build's latency waitable
        SDL_GPUTexture* target = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window_, &target, nullptr, nullptr) || target == nullptr)
        {
            presented_.clear(); // nothing reached the screen
            SDL_SubmitGPUCommandBuffer(commands);
            return;
        }
        ImGui_ImplSDLGPU3_PrepareDrawData(draw_data, commands);
        SDL_GPUColorTargetInfo info{};
        info.texture = target;
        info.clear_color = {.r = CLEAR_COLOR.x, .g = CLEAR_COLOR.y, .b = CLEAR_COLOR.z, .a = CLEAR_COLOR.w};
        info.load_op = SDL_GPU_LOADOP_CLEAR;
        info.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &info, 1, nullptr);
        ImGui_ImplSDLGPU3_RenderDrawData(draw_data, commands, pass);
        SDL_EndGPURenderPass(pass);
        SDL_SubmitGPUCommandBuffer(commands);
    }

    void app::wait_for_vblank()
    {
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
        const double hz = mode != nullptr && mode->refresh_rate > 0.0f ? mode->refresh_rate : 60.0;
        SDL_DelayNS(static_cast<Uint64>(1e9 / hz));
    }

    // ---------------------------------------------------------------- platform services

    void app::load_fonts()
    {
        font_source ui;
        font_source mono;
#ifdef __APPLE__
        const auto first = [](std::initializer_list<const char*> paths) {
            std::error_code ec;
            for (const char* path : paths)
            {
                if (std::filesystem::is_regular_file(path, ec))
                {
                    return font_source{.path = path};
                }
            }
            return font_source{};
        };
        ui = first({"/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Helvetica.ttc"});
        mono = first({"/System/Library/Fonts/SFNSMono.ttf", "/System/Library/Fonts/Menlo.ttc"});
#else
        // fontconfig picks the fonts the desktop is set to use
        const auto match = [](const char* name) {
            font_source found;
            FcPattern* pattern = FcNameParse(reinterpret_cast<const FcChar8*>(name));
            if (pattern == nullptr)
            {
                return found;
            }
            FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
            FcDefaultSubstitute(pattern);
            FcResult result = FcResultNoMatch;
            FcPattern* font = FcFontMatch(nullptr, pattern, &result);
            FcChar8* file = nullptr;
            int index = 0;
            if (font != nullptr && FcPatternGetString(font, FC_FILE, 0, &file) == FcResultMatch)
            {
                FcPatternGetInteger(font, FC_INDEX, 0, &index);
                const std::filesystem::path path = reinterpret_cast<const char*>(file);
                const std::string ext = path.extension().string();
                if (ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".TTF" || ext == ".OTF")
                {
                    // the upper bits name a variable font's instance, which imgui can't pick; the face is below
                    found = {.path = path, .index = index & 0xFFFF};
                }
            }
            if (font != nullptr)
            {
                FcPatternDestroy(font);
            }
            FcPatternDestroy(pattern);
            return found;
        };
        if (FcInit() != FcFalse)
        {
            ui = match("sans-serif");
            mono = match("monospace");
        }
#endif
        add_fonts(ui, mono);
    }

    std::function<void()> app::waker() const
    {
        return push_wake;
    }

    bool app::custom_frame() const
    {
        return CUSTOM_FRAME;
    }

    bool app::is_maximized() const
    {
        return (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED) != 0;
    }

    void app::minimize_window()
    {
        SDL_MinimizeWindow(window_);
    }

    void app::toggle_maximize()
    {
        if (is_maximized())
        {
            SDL_RestoreWindow(window_);
        }
        else
        {
            SDL_MaximizeWindow(window_);
        }
    }

    void app::set_window_title(const std::string& title)
    {
        SDL_SetWindowTitle(window_, title.c_str());
    }

    void app::message_box(const std::string& title, const std::string& text, bool error)
    {
        SDL_ShowSimpleMessageBox(error ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_WARNING, title.c_str(), text.c_str(),
                                 window_);
    }

    // the system's own picker: the desktop portal (gtk or kde) on linux, NSOpenPanel on macos.
    // SDL answers asynchronously, so this pumps events until it does, as a modal dialog would
    std::optional<std::filesystem::path> app::file_dialog(bool save, const std::filesystem::path& initial)
    {
        struct answer
        {
            std::mutex lock;
            std::atomic<bool> done = false;
            std::optional<std::filesystem::path> path;
            std::string error; // set when no dialog could be shown at all
        } result;
        const auto callback = [](void* data, const char* const* files, int) {
            auto* out = static_cast<answer*>(data);
            {
                const std::scoped_lock guard(out->lock);
                if (files == nullptr)
                {
                    const char* error = SDL_GetError();
                    out->error = error != nullptr && *error != '\0' ? error : "The system's file dialog failed.";
                }
                else if (files[0] != nullptr)
                {
                    const std::string_view utf8 = files[0];
                    out->path = std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
                }
            }
            out->done = true;
            push_wake();
        };
        static constexpr std::array<SDL_DialogFileFilter, 2> filters{{
            {.name = "Text Documents (*.txt)", .pattern = "txt"},
            {.name = "All Files", .pattern = "*"},
        }};
        // a bare name such as "Untitled.txt" would resolve against the working directory, which is / for an app
        // started from the macos finder; start in the home folder's Documents (or home) instead
        std::filesystem::path start_path = initial;
        if (!initial.empty() && initial.is_relative())
        {
            if (const char* home = std::getenv("HOME"); home != nullptr)
            {
                std::error_code ec;
                const std::filesystem::path documents = std::filesystem::path(home) / "Documents";
                start_path =
                    (std::filesystem::is_directory(documents, ec) ? documents : std::filesystem::path(home)) / initial;
            }
        }
        const std::string location = path_to_utf8(start_path);
        const char* start = location.empty() ? nullptr : location.c_str();
        SDL_ClearError(); // so a failure reported without a message isn't paired with a stale one
        if (save)
        {
            SDL_ShowSaveFileDialog(callback, &result, window_, filters.data(), static_cast<int>(filters.size()), start);
        }
        else
        {
            SDL_ShowOpenFileDialog(callback, &result, window_, filters.data(), static_cast<int>(filters.size()), start,
                                   false);
        }
        // the dialog owns input meanwhile: presses meant for us are dropped, but releases, focus and window changes
        // still reach the app so nothing is left held or stale, and a close is acted on once the dialog is done
        bool quit = false;
        while (!result.done)
        {
            SDL_Event event;
            if (!SDL_WaitEventTimeout(&event, 50))
            {
                continue;
            }
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                quit = true;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_TEXT_INPUT:
            case SDL_EVENT_TEXT_EDITING:
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_DROP_FILE:
                // also how macos delivers "open with" and dock drops; opened once the dialog is done
                if (event.drop.data != nullptr)
                {
                    const std::string_view utf8 = event.drop.data;
                    deferred_drop_ = std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
                }
                break;
            case SDL_EVENT_DROP_BEGIN:
            case SDL_EVENT_DROP_TEXT:
            case SDL_EVENT_DROP_COMPLETE:
                break;
            default:
                handle_event(event);
                break;
            }
        }
        if (quit)
        {
            SDL_Event event{};
            event.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&event);
        }
        frames_ = 2;
        const std::scoped_lock guard(result.lock);
        if (!result.error.empty())
        {
            message_box("Simple Notepad", "Could not show the file dialog.\n\n" + result.error, true);
        }
        return result.path;
    }

    std::filesystem::path app::settings_path()
    {
        std::error_code ec;
        std::filesystem::path dir;
#ifdef __APPLE__
        if (const char* home = std::getenv("HOME"); home != nullptr)
        {
            dir = std::filesystem::path(home) / "Library" / "Application Support" / "Simple Notepad";
        }
#else
        if (const char* config = std::getenv("XDG_CONFIG_HOME"); config != nullptr && *config != '\0')
        {
            dir = std::filesystem::path(config) / "simple_notepad";
        }
        else if (const char* home = std::getenv("HOME"); home != nullptr)
        {
            dir = std::filesystem::path(home) / ".config" / "simple_notepad";
        }
#endif
        if (dir.empty())
        {
            return {};
        }
        std::filesystem::create_directories(dir, ec);
        return dir / "settings.ini";
    }
} // namespace simple_notepad
