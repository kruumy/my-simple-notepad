#pragma once

#include "editor.h"
#include "text_file.h"
#ifdef _WIN32
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#endif
#include <filesystem>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <vector>

struct ImFont;
#ifndef _WIN32
struct SDL_Window;
struct SDL_GPUDevice;
union SDL_Event;
#endif

namespace simple_notepad
{
    class app
    {
      public:
        int run(const std::filesystem::path& open_path);

      private:
        enum class action : std::uint8_t
        {
            none,
            new_file,
            open_file,
            open_dropped,
            reload,
            exit,
        };

        // a file read and highlighted on a worker thread
        struct opened
        {
            std::filesystem::path path;
            text_file file;
            const syntax::language* language;
            std::vector<syntax::span> spans;
        };

        // a save in flight and the document state it writes
        struct save_job
        {
            std::future<std::optional<file_stamp>> result;
            std::uint64_t state;
            text_encoding encoding;
            bool crlf;
            action then;           // performed once the save succeeds
            bool repeated = false; // a big file saved again soon after the last save
        };

        // an area of the window in imgui's coordinates
        struct rect
        {
            float min_x = 0.0f;
            float min_y = 0.0f;
            float max_x = 0.0f;
            float max_y = 0.0f;

            [[nodiscard]] bool contains(float x, float y) const
            {
                return x >= min_x && x < max_x && y >= min_y && y < max_y;
            }
        };

        // a font file and the face to use from it
        struct font_source
        {
            std::filesystem::path path;
            int index = 0;
        };

        struct settings
        {
            bool wrap = true;
            bool minimap = true;
            bool highlight = true;
            float zoom = 1.0f;
        };

        // window and device
#ifdef _WIN32
        HWND hwnd_ = nullptr;
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
        Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
        HANDLE frame_ready_ = nullptr; // signalled when the gpu can take another frame
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
#else
        SDL_Window* window_ = nullptr;
        SDL_GPUDevice* gpu_ = nullptr; // vulkan on linux, metal on macos
#endif
        std::vector<char> presented_; // draw data of the frame on screen, to skip identical frames
        bool running_ = true;
        bool focused_ = true;
        bool in_frame_ = false;
        bool sizing_ = false; // the window edge is being dragged
        int frames_ = 3;
        float dpi_scale_ = 1.0f;

        // document
        text_file doc_;
        std::filesystem::path path_;
        editor editor_;
        std::uint64_t saved_state_ = 0;
        bool format_changed_ = false; // encoding or line endings edited
        std::future<opened> opening_;
        std::optional<save_job> saving_;
        double big_save_time_ = -100.0; // when the last save of a big file started
        bool save_warning_ = false;     // shows the repeated big save popup
        bool save_warned_ = false;
        bool reload_prompt_ = false; // another program changed the file
        std::string title_utf8_;
        rect caption_; // strip of the menu bar that drags the window
        rect title_;   // bounds of the title text, right-click copies the path
        bool title_menu_ = false;

        // view
        settings settings_;
        ImFont* ui_font_ = nullptr;
        ImFont* editor_font_ = nullptr;
        float zoom_shown_ = 1.0f;
        bool ready_ = false;

        // find bar
        bool find_open_ = false;
        bool find_focus_ = false;
        bool show_replace_ = false;
        bool match_case_ = false;
        bool find_cycling_ = false;
        float find_anim_ = 0.0f;
        float replace_anim_ = 0.0f;
        std::string find_text_;
        std::string replace_text_;

        // go to line
        bool goto_open_ = false;
        std::string goto_text_;

        // feedback
        std::string toast_;
        double toast_time_ = -10.0;
        action pending_ = action::none;
        std::filesystem::path dropped_path_;
        double modal_time_ = 0.0;

        // platform layer: app_win32.cpp on windows, app_sdl.cpp elsewhere
#ifdef _WIN32
        static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
        LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);
        [[nodiscard]] LRESULT hit_test(LPARAM lparam) const;
        bool create_device();
        void create_target();
        void resize(UINT width, UINT height);
#else
        friend struct sdl_callbacks;
        std::optional<std::filesystem::path> deferred_drop_; // a file sent while a file dialog was open
        void handle_event(const SDL_Event& event);
        [[nodiscard]] int hit_test(float x, float y) const; // an SDL_HitTestResult
        [[nodiscard]] float ui_scale() const;
#endif
        void load_fonts();
        void new_backend_frame();
        void present();
        void wait_for_vblank();
        [[nodiscard]] std::function<void()> waker() const; // wakes the event loop from any thread
        [[nodiscard]] bool custom_frame() const;           // the menu bar doubles as the title bar
        [[nodiscard]] bool is_maximized() const;
        void minimize_window();
        void toggle_maximize();
        void set_window_title(const std::string& title);
        void message_box(const std::string& title, const std::string& text, bool error);
        std::optional<std::filesystem::path> file_dialog(bool save, const std::filesystem::path& initial);
        static std::filesystem::path settings_path();

        void add_fonts(const font_source& ui, const font_source& mono);
        void set_dpi(float scale);
        void frame();
        [[nodiscard]] bool animating() const;
        [[nodiscard]] bool dirty() const;
        [[nodiscard]] bool can_wrap() const; // false for files too big to rewrap on every zoom step
        [[nodiscard]] bool same_as_presented();

        void draw_menu();
        void draw_caption();
        void draw_find_bar();
        void draw_editor();
        void draw_status_bar();
        bool begin_modal(const char* id); // fades the modal in; always pair with end_modal
        void end_modal(bool shown);
        void draw_unsaved_modal();
        void draw_reload_modal();
        void draw_save_warning();
        void draw_goto_modal();
        void go_to_line();
        void handle_shortcuts();

        void request(action next);
        void perform(action next);
        void open(const std::filesystem::path& path);
        void save(bool save_as, action then = action::none);
        template <typename write_type> void end_save(const save_job& job, write_type write);
        [[nodiscard]] bool still_opening(); // and says so: edits and saves wait for a loading file
        void poll_io();                     // collects finished loads and saves
        void finish_open();
        void finish_save(); // waits if the save is still running
        void check_disk();
        bool select_match(size_t from, bool backward);
        void find_next(bool backward);
        void replace_next();
        void replace_all();
        void format_json();
        [[nodiscard]] static std::string pretty_json(std::string_view text);
        void set_zoom(float zoom);
        void show_toast(std::string text);
        void update_title();
        void set_path(std::filesystem::path path); // also picks the highlighting language

        void load_settings();
        void save_settings() const;
    };
} // namespace simple_notepad
