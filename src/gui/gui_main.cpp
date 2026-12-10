#include "file.hpp"
#include "gui/editor.hpp"
#include "gui/icons.hpp"
#include "gui/theme.hpp"
#include "version.hpp"
#include "gui/tools.hpp"
#include "gui/undo_stress.hpp"
#include "log.hpp"
#include "recent.hpp"
#include "render/bitmap.hpp"
#include "utf8.hpp"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h" // the menu bar's top offset

#include <windows.h>

#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

constexpr int WINDOW_WIDTH = 1280;
constexpr int WINDOW_HEIGHT = 900;
constexpr float UI_FONT_SIZE = 17.0f;
constexpr const char* ABOUT_TITLE = "About Hanko";
constexpr DWORD DIALOG_PATH_BUFFER = 32768; // long paths (the manifest allows them)
constexpr float ICON_SIZE = 15.0f;
constexpr float ICON_WIDTH = 18.0f;
constexpr float ICON_OFFSET_Y = 0.0f;
constexpr const wchar_t* WINDOW_CLASS = L"hanko";
constexpr const wchar_t* APP_NAME = L"Hanko";
// One Hanko at a time: a second launch hands its files to the running one (WM_COPYDATA) and
// exits. The mutex says one runs; the window property marks the window that took the mutex.
constexpr const wchar_t* INSTANCE_MUTEX = L"Local\\RoyalPizza.Hanko";
constexpr const wchar_t* PRIMARY_PROPERTY = L"RoyalPizza.Hanko.Primary";
constexpr ULONG_PTR OPEN_FILES_MESSAGE = 0x484E4B4F; // "HNKO": our WM_COPYDATA, files to open
constexpr int FIND_PRIMARY_TRIES = 100;              // it may still be starting: 5 s
constexpr DWORD FIND_PRIMARY_WAIT_MS = 50;
constexpr UINT FORWARD_TIMEOUT_MS = 5000;
constexpr const wchar_t* APP_USER_MODEL_ID = L"RoyalPizza.Hanko"; // Company.Product
constexpr const char* ERROR_TITLE = "Hanko";
constexpr const char* CLOSE_TITLE = "Unsaved changes";
constexpr const char* QUIT_TITLE = "Quit Hanko";
constexpr const char* TAB_LIST_POPUP = "open files";
constexpr const wchar_t* PDF_OPEN_FILTER = L"PDF files (*.pdf)\0*.pdf\0All files (*.*)\0*.*\0";
constexpr const wchar_t* PDF_SAVE_FILTER = L"PDF files (*.pdf)\0*.pdf\0";
constexpr const wchar_t* STAMPS_FILTER = L"Hanko stamps (*.hanko-stamps)\0*.hanko-stamps\0";
constexpr const wchar_t* STAMPS_EXTENSION_WIDE = L"hanko-stamps";
constexpr const char* STAMPS_EXPORT_NAME = "Stamps.hanko-stamps"; // suggested file name
// The UI fonts by ThemeFont, from the Windows fonts folder, each with a second font merged
// in for the glyphs it lacks or leaves out: Japanese text for Segoe UI, and for the Japanese
// textbook font the backslash and tilde, which it draws as yen and overline (JIS X 0201).
struct UiFontFiles
{
    const char* main;
    int face;           // in a font collection (.ttc)
    bool jis_roman;     // leave out the backslash and tilde
    const char* second; // merged in, or nullptr
};
constexpr UiFontFiles UI_FONT_FILES[THEME_FONT_COUNT] = {
    { "segoeui.ttf", 0, false, "YuGothR.ttc" },
    { "UDDigiKyokashoN-R.ttc", 1, true, "segoeui.ttf" }, // face 1: NP, the proportional one
};
constexpr const char* TYPING_FONT_FILE = "arial.ttf";
constexpr ImWchar JIS_ROMAN_GLYPHS[] = { 0x5C, 0x5C, 0x7E, 0x7E, 0 }; // ranges, 0-ended
constexpr float TOOLBAR_GROUP_GAP = 24.0f;
constexpr float STAMPS_PANEL_WIDTH = 230.0f;
constexpr float STAMPS_STRIP_PADDING = 4.0f; // around the unfold button of the folded panel
constexpr float STATUS_GAP = 24.0f;
constexpr int IDLE_FRAMES_BEFORE_WAIT = 3; // frames after the last input before sleeping
constexpr UINT SWAP_CHAIN_BUFFERS = 2;
constexpr DWORD OCCLUDED_SLEEP_MS = 10;
// The log, in the AppData folder (writable without admin, wherever the exe is). The run before
// is kept; runs with test options write their own file so they never replace the person's.
constexpr const char* LOG_FILE_NAME = "hanko.log";
constexpr const char* PREVIOUS_LOG_FILE_NAME = "hanko.previous.log";
constexpr const char* TEST_LOG_FILE_NAME = "hanko-test.log";
constexpr int SCREENSHOT_FRAMES = 5;    // frames drawn before a --screenshot is taken
constexpr int TEST_DRAG_FRAMES = 10;    // --test-drag: frames to move from start to end
constexpr int TEST_PRESS_FRAME = 2;     // --test-hand: the button goes down on this frame
constexpr int SOAK_ZOOM_FRAMES = 7;     // --test-soak: a new zoom every so many frames
constexpr int SOAK_STAMP_FRAMES = 20;   // a stamp placed, then deleted half way
constexpr int SOAK_REOPEN_FRAMES = 300; // the file closed and opened again
constexpr double MAX_SOAK_SECONDS = 7.0 * 24.0 * 3600.0;
constexpr float WINDOW_BUTTON_WIDTH = 46.0f; // like Windows' caption buttons, at 100%
constexpr float TOP_RESIZE_BAND = 4.0f;      // pixels at the top that resize, at 100%
constexpr float TITLE_TOP_PADDING = 3.0f;    // above the menus, at 100%
constexpr float MIN_WINDOW_HEIGHT = 300.0f;  // at 100%
constexpr float WINDOW_GLYPH_SIZE = 10.0f;   // the window buttons' glyphs, at 100%
constexpr float WINDOW_RESTORE_SHIFT = 0.4f; // restore: offset of the back square, of half
constexpr float TITLE_ICON_RADIUS = 0.36f;   // of the title row's height
constexpr ImU32 TITLE_ICON_COLOR = IM_COL32(200, 30, 36, 255); // the seal's red
constexpr ImU32 CLOSE_BUTTON_HOVER = IM_COL32(196, 43, 28, 255);
// --test-signature: a wave across the pad and a dot after it, in pad points.
constexpr int TEST_SIGNATURE_POINTS = 200;
constexpr double TEST_SIGNATURE_WAVES = 3.0;
constexpr double TEST_SIGNATURE_LEFT = 20.0;
constexpr double TEST_SIGNATURE_WIDTH = 180.0;
constexpr double TEST_SIGNATURE_MIDDLE = 45.0;
constexpr double TEST_SIGNATURE_AMPLITUDE = 15.0;
constexpr Point TEST_SIGNATURE_DOT = { 215.0, 30.0 };
constexpr double TWO_PI = 6.283185307179586;

// Handle names for --test-resize.
struct HandleName
{
    const char* name;
    Handle handle;
};

constexpr HandleName HANDLE_NAMES[] = {
    { "top-left", Handle::TOP_LEFT },         { "top", Handle::TOP },
    { "top-right", Handle::TOP_RIGHT },       { "right", Handle::RIGHT },
    { "bottom-right", Handle::BOTTOM_RIGHT }, { "bottom", Handle::BOTTOM },
    { "bottom-left", Handle::BOTTOM_LEFT },   { "left", Handle::LEFT },
    { "line-start", Handle::LINE_START },     { "line-end", Handle::LINE_END },
};

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam,
                                                             LPARAM lparam);

// The window, the GPU device and what the window procedure needs to hand to the main loop.
// One window per process.
struct Gui
{
    HWND hwnd = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11RenderTargetView* render_target = nullptr;
    bool occluded = false;
    UINT resize_width = 0;
    UINT resize_height = 0;
    std::vector<std::string> pending_files;    // dropped, or sent by another launch
    bool test_run = false;                     // started with test options (--...)
    bool primary = false;                      // other launches hand their files to this one
    int screenshot_frames = SCREENSHOT_FRAMES; // --test-frames: wait longer before it
    std::string error_message;
    bool show_error = false;
    bool quit = false;
    std::vector<DocumentTab> tabs;
    int active = -1;     // the selected tab
    int select_tab = -1; // make this tab selected on the next frame
    int next_tab_id = 1;
    int close_tab_request = -1; // ask about unsaved changes before closing this tab
    // Close Others / Close All: ids of the tabs still to close, one at a time, so each with
    // unsaved changes is asked about. Cancel (or a failed save) drops the rest.
    std::vector<int> close_queue;
    bool open_tab_list = false; // --test-tab-list: open the list of open files
    // --test-hand: the mouse held here (client pixels) every frame, button down if grabbing.
    bool test_mouse = false;
    float test_mouse_x = 0.0f;
    float test_mouse_y = 0.0f;
    bool test_mouse_down = false;
    bool test_drag = false; // --test-drag: then move to (test_drag_x, test_drag_y), held
    bool test_drop = false; // --test-drag-drop: and let go at the end
    float test_drag_x = 0.0f;
    float test_drag_y = 0.0f;
    bool test_escape = false;  // --test-escape: Escape is pressed on TEST_PRESS_FRAME
    bool quit_request = false; // ask about unsaved changes before quitting
    bool quit_confirmed = false;
    float dpi_scale = 1.0f;
    int idle_frames = 0;
    HICON icon_big = nullptr; // the seal from app.rc at the window's DPI
    HICON icon_small = nullptr;
    bool show_about = false;
    Tools tools;
    float new_dpi_scale = 0.0f;           // set by WM_DPICHANGED, applied before the next frame
    ImFont* fonts[THEME_FONT_COUNT] = {}; // by ThemeFont; nullptr if missing
    std::string screenshot_path; // --screenshot: save the window after a few frames, then quit
    int frames_drawn = 0;
    // --test-soak seconds: keep zooming, scrolling, placing and deleting markups and reopening
    // the file until then, so memory and handles can be watched from outside.
    ULONGLONG soak_end = 0;
    int soak_frame = 0;
    // The recent files in the File menu, newest first. Test runs don't change it unless
    // --test-recent.
    std::vector<std::string> recent_files;
    bool remember_files = true;
    UndoStress undo_stress; // --test-undo-stress gestures out.pdf
    int undo_stress_gestures = 0;
    std::string undo_stress_out;

    // The title row (the menu bar, drawn where the title bar was), in client pixels as of the
    // last frame, for WM_NCHITTEST: the icon, the end of the menus, the window buttons.
    float title_height = 0.0f;
    float title_menus_top = 0.0f; // the padding above the menus
    float title_menus_end = 0.0f;
    float title_buttons_start = 0.0f;
    float title_button_width = 0.0f;
    // The window buttons are Windows' own hit-test codes (HTMINBUTTON, HTMAXBUTTON, HTCLOSE):
    // they work behind ImGui's dialogs, and the maximize button shows Windows 11's snap
    // layouts. Their hover and press come as non-client mouse messages; 0 when none.
    WPARAM hovered_button = 0;
    WPARAM pressed_button = 0;
};

static Gui gui;

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
static bool create_device();
static void destroy_device();
static void create_render_target();
static void destroy_render_target();
static void setup_imgui(float dpi_scale);
static void apply_style(float dpi_scale);
static ImFont* add_font_file(const char* name, int face, bool merge, bool jis_roman);
static void merge_icon_font();
static void use_theme_font();
static void draw_title();
static void run_frame();
static DocumentTab* active_tab();
static bool any_busy();
static bool any_unsaved();
static void draw_menu();
static void draw_window_buttons();
static LRESULT title_hit_test(HWND hwnd, LPARAM lparam);
static LRESULT calculate_client_area(HWND hwnd, WPARAM wparam, LPARAM lparam);
static bool is_window_button(WPARAM hit);
static void leave_room_for_taskbar(HWND hwnd, RECT& client);
static void press_window_button(WPARAM hit);
static void draw_toolbar();
static void toolbar_group_gap();
static void draw_tabs();
static void draw_status_bar(float height);
static void draw_dialogs();
static void handle_shortcuts();
static void open_file(const std::string& path);
static void remember_file(const std::string& path);
static void draw_recent_files();
static void drop_missing_recent_files();
static void open_recent(std::string path);
static bool save_tab(DocumentTab& tab, bool choose_file);
static void request_close_tab(int index);
static void close_queued_tabs();
static void draw_tab_menu(int index);
static void draw_tab_list_button(float width);
static void queue_close_others(int index);
static void queue_close_all();
static void close_tab(int index);
static void show_error(const std::string& message);
static void open_file_dialog();
static bool ask_open_file(const wchar_t* filter, std::string& path);
static bool save_file_dialog(std::string& path);
static bool ask_save_file(const wchar_t* filter, const wchar_t* extension, std::string& path);
static void import_stamps(const std::string& path);
static void export_stamps();
static bool is_stamps_file(const std::string& path);
static void read_command_line();
static bool hand_to_running_hanko();
static void log_start();
static LONG WINAPI log_crash(EXCEPTION_POINTERS* exception);
static BOOL CALLBACK find_primary_window(HWND hwnd, LPARAM found);
static bool receive_files(const COPYDATASTRUCT* data);
static bool values_follow(LPWSTR* arguments, int count, int i, int values);
static void test_signature();
static void soak_step();
static void save_screenshot();
static void set_window_icons(UINT dpi);

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    if (hand_to_running_hanko())
    {
        return 0;
    }
    std::string folder = file_app_data_folder();
    log_open_file(folder + (gui.test_run ? TEST_LOG_FILE_NAME : LOG_FILE_NAME),
                  gui.test_run ? "" : folder + PREVIOUS_LOG_FILE_NAME);
    SetUnhandledExceptionFilter(log_crash);
    log_start();
    // Our own taskbar identity, so a pinned Hanko still matches after the exe moves (without
    // one Windows goes by the exe's path). Before any window is made.
    if (FAILED(SetCurrentProcessExplicitAppUserModelID(APP_USER_MODEL_ID)))
    {
        log_warning("can't set the taskbar app id");
    }
    float dpi_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(
        MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_CLASSDC;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = WINDOW_CLASS;
    RegisterClassExW(&window_class);

    gui.hwnd =
        CreateWindowW(WINDOW_CLASS, APP_NAME, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                      (int)(WINDOW_WIDTH * dpi_scale), (int)(WINDOW_HEIGHT * dpi_scale), nullptr,
                      nullptr, instance, nullptr);
    if (gui.hwnd == nullptr || !create_device())
    {
        log_error("can't create the window or the Direct3D 11 device");
        destroy_device();
        UnregisterClassW(WINDOW_CLASS, instance);
        log_close_file();
        return 1;
    }

    if (gui.primary)
    {
        SetPropW(gui.hwnd, PRIMARY_PROPERTY, (HANDLE)1);
    }
    set_window_icons(GetDpiForWindow(gui.hwnd));
    // The frame changes (WM_NCCALCSIZE drops the title bar): recalculated before showing.
    SetWindowPos(gui.hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    DragAcceptFiles(gui.hwnd, TRUE);
    ShowWindow(gui.hwnd, show);
    UpdateWindow(gui.hwnd);

    // The monitor the window actually opened on decides the scale.
    dpi_scale = (float)GetDpiForWindow(gui.hwnd) / (float)USER_DEFAULT_SCREEN_DPI;
    setup_imgui(dpi_scale);
    gui.dpi_scale = dpi_scale;
    tools_init(gui.tools);
    recent_load(recent_path(), gui.recent_files);
    drop_missing_recent_files();
    Theme theme = Theme::MATSURI;
    if (!theme_from_key(gui.tools.settings.theme, theme))
    {
        log_warning("unknown theme %s in the settings; using Matsuri",
                    gui.tools.settings.theme.c_str());
    }
    gui.tools.theme_request = (int)theme;
    log_info("monitor scale %d%%, theme %s, %zu stamps", (int)(dpi_scale * 100.0f + 0.5f),
             theme_name(theme), gui.tools.stamps.size());
    read_command_line();

    // Main loop: messages, then one frame. Everything runs on this thread.
    while (!gui.quit)
    {
        // Nothing has happened for a few frames and nothing is waiting to render: sleep until
        // the next message instead of redrawing the same picture.
        if (gui.idle_frames >= IDLE_FRAMES_BEFORE_WAIT && gui.screenshot_path.empty() &&
            gui.soak_end == 0 && !gui.undo_stress.running)
        {
            WaitMessage();
            gui.idle_frames = 0;
        }

        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            gui.idle_frames = 0;
            if (msg.message == WM_QUIT)
            {
                gui.quit = true;
            }
        }
        if (gui.quit)
        {
            break;
        }

        if (gui.occluded && gui.swap_chain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
        {
            Sleep(OCCLUDED_SLEEP_MS);
            continue;
        }
        gui.occluded = false;

        if (gui.resize_width != 0 && gui.resize_height != 0)
        {
            destroy_render_target();
            gui.swap_chain->ResizeBuffers(0, gui.resize_width, gui.resize_height,
                                          DXGI_FORMAT_UNKNOWN, 0);
            gui.resize_width = 0;
            gui.resize_height = 0;
            create_render_target();
        }

        if (gui.new_dpi_scale > 0.0f)
        {
            apply_style(gui.new_dpi_scale);
            gui.dpi_scale = gui.new_dpi_scale;
            for (DocumentTab& tab : gui.tabs)
            {
                viewer_set_dpi_scale(tab.viewer, gui.new_dpi_scale);
            }
            gui.new_dpi_scale = 0.0f;
        }

        if (gui.tools.theme_request >= 0 && gui.tools.theme_request < THEME_COUNT)
        {
            theme_apply((Theme)gui.tools.theme_request, gui.dpi_scale);
            use_theme_font();
            gui.tools.theme_request = -1;
        }

        soak_step();
        run_frame();
        DocumentTab* stress_tab = active_tab();
        if (gui.undo_stress.running && stress_tab != nullptr &&
            !undo_stress_check(gui.undo_stress, *stress_tab))
        {
            // Quits without asking; the result was saved to the given file.
            gui.quit_confirmed = true;
            PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
        }
        gui.idle_frames = any_busy() || gui.tools.drag_scrolling ? 0 : gui.idle_frames + 1;
    }

    for (DocumentTab& tab : gui.tabs)
    {
        editor_close(tab);
    }
    tools_shutdown(gui.tools);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroy_device();
    DestroyWindow(gui.hwnd);
    UnregisterClassW(WINDOW_CLASS, instance);
    log_info("exiting");
    log_close_file();
    return 0;
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam))
    {
        return 1;
    }

    switch (msg)
    {
        case WM_NCCALCSIZE:
            return calculate_client_area(hwnd, wparam, lparam);

        case WM_NCHITTEST:
            return title_hit_test(hwnd, lparam);

        // The window buttons' mouse messages are non-client ones: hover and click are handled
        // here (left to DefWindowProc, it would draw old-style buttons over ours).
        case WM_NCMOUSEMOVE:
        {
            bool on_button = is_window_button(wparam);
            gui.hovered_button = on_button ? wparam : 0;
            if (gui.pressed_button != gui.hovered_button)
            {
                gui.pressed_button = 0;
            }
            TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd, 0 };
            TrackMouseEvent(&track);
            break;
        }

        case WM_NCMOUSELEAVE:
        case WM_MOUSEMOVE:
            gui.hovered_button = 0;
            gui.pressed_button = 0;
            break;

        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (is_window_button(wparam))
            {
                gui.pressed_button = wparam;
                return 0;
            }
            break;

        case WM_NCLBUTTONUP:
            if (is_window_button(wparam))
            {
                if (gui.pressed_button == wparam)
                {
                    press_window_button(wparam);
                }
                gui.pressed_button = 0;
                return 0;
            }
            break;

        case WM_GETMINMAXINFO:
        {
            // Wide enough for the menus and the window buttons side by side.
            MINMAXINFO* info = (MINMAXINFO*)lparam;
            RECT frame = { 0, 0, 0, 0 };
            AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
            LONG width = (LONG)(gui.title_menus_end + 3.0f * gui.title_button_width) +
                         (frame.right - frame.left);
            LONG height = (LONG)(MIN_WINDOW_HEIGHT * gui.dpi_scale);
            info->ptMinTrackSize.x = std::max(info->ptMinTrackSize.x, width);
            info->ptMinTrackSize.y = std::max(info->ptMinTrackSize.y, height);
            return 0;
        }

        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED)
            {
                gui.resize_width = (UINT)LOWORD(lparam);
                gui.resize_height = (UINT)HIWORD(lparam);
            }
            return 0;

        case WM_SYSCOMMAND:
            // Alt alone would open the window menu and freeze the frame loop.
            if ((wparam & 0xFFF0) == SC_KEYMENU)
            {
                return 0;
            }
            break;

        case WM_COPYDATA:
            if (receive_files((const COPYDATASTRUCT*)lparam))
            {
                return TRUE;
            }
            break;

        case WM_DROPFILES:
        {
            // Every dropped file, each in its own tab.
            HDROP drop = (HDROP)wparam;
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; i++)
            {
                UINT len = DragQueryFileW(drop, i, nullptr, 0);
                std::vector<wchar_t> name((size_t)len + 1);
                std::string path;
                if (len > 0 && DragQueryFileW(drop, i, name.data(), len + 1) > 0 &&
                    utf8_from_wide(name.data(), path))
                {
                    gui.pending_files.push_back(path);
                }
            }
            DragFinish(drop);
            return 0;
        }

        case WM_DPICHANGED:
        {
            // Moved to a monitor with another scale: take Windows' suggested size, rescale.
            const RECT* suggested = (const RECT*)lparam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            gui.new_dpi_scale = (float)HIWORD(wparam) / (float)USER_DEFAULT_SCREEN_DPI;
            // Until the next frame lays the title row out again, hit tests use it rescaled.
            float ratio = gui.new_dpi_scale / gui.dpi_scale;
            gui.title_height *= ratio;
            gui.title_menus_top *= ratio;
            gui.title_menus_end *= ratio;
            gui.title_button_width *= ratio;
            gui.title_buttons_start =
                (float)(suggested->right - suggested->left) - 3.0f * gui.title_button_width;
            set_window_icons(HIWORD(wparam));
            return 0;
        }

        case WM_CLOSE:
            // Unsaved changes: ask first (the answer closes the window again, confirmed).
            if (any_unsaved() && !gui.quit_confirmed)
            {
                gui.quit_request = true;
                gui.idle_frames = 0;
                return 0;
            }
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static bool create_device()
{
    DXGI_SWAP_CHAIN_DESC description = {};
    description.BufferCount = SWAP_CHAIN_BUFFERS;
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.BufferDesc.RefreshRate.Numerator = 60;
    description.BufferDesc.RefreshRate.Denominator = 1;
    description.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.OutputWindow = gui.hwnd;
    description.SampleDesc.Count = 1;
    description.Windowed = TRUE;
    description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL level;
    HRESULT result = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &description,
        &gui.swap_chain, &gui.device, &level, &gui.context);
    if (result == DXGI_ERROR_UNSUPPORTED)
    {
        // No usable GPU: Windows' software rasterizer.
        result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels,
                                               2, D3D11_SDK_VERSION, &description, &gui.swap_chain,
                                               &gui.device, &level, &gui.context);
    }
    if (FAILED(result))
    {
        return false;
    }

    create_render_target();
    return true;
}

static void destroy_device()
{
    destroy_render_target();
    if (gui.swap_chain != nullptr)
    {
        gui.swap_chain->Release();
        gui.swap_chain = nullptr;
    }
    if (gui.context != nullptr)
    {
        gui.context->Release();
        gui.context = nullptr;
    }
    if (gui.device != nullptr)
    {
        gui.device->Release();
        gui.device = nullptr;
    }
}

static void create_render_target()
{
    ID3D11Texture2D* back_buffer = nullptr;
    if (FAILED(gui.swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))))
    {
        return;
    }
    gui.device->CreateRenderTargetView(back_buffer, nullptr, &gui.render_target);
    back_buffer->Release();
}

static void destroy_render_target()
{
    if (gui.render_target != nullptr)
    {
        gui.render_target->Release();
        gui.render_target = nullptr;
    }
}

static void setup_imgui(float dpi_scale)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // no imgui.ini next to the exe
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    apply_style(dpi_scale);

    // One font per ThemeFont, each with the icons merged in; Segoe UI is on every Windows,
    // and ImGui's built-in font stands in for any that is missing.
    for (int i = 0; i < THEME_FONT_COUNT; i++)
    {
        const UiFontFiles& files = UI_FONT_FILES[i];
        gui.fonts[i] = add_font_file(files.main, files.face, false, files.jis_roman);
        if (gui.fonts[i] == nullptr)
        {
            continue;
        }
        if (files.second != nullptr)
        {
            add_font_file(files.second, 0, true, false);
        }
        merge_icon_font();
    }
    if (gui.fonts[(int)ThemeFont::SEGOE] == nullptr)
    {
        gui.fonts[(int)ThemeFont::SEGOE] = io.Fonts->AddFontDefault();
        merge_icon_font();
    }
    // The markups' own font (Arial for Helvetica, as stamp/markup.cpp draws it), for typing.
    gui.tools.typing_font = add_font_file(TYPING_FONT_FILE, 0, false, false);
    use_theme_font();

    ImGui_ImplWin32_Init(gui.hwnd);
    ImGui_ImplDX11_Init(gui.device, gui.context);
}

// A font (face in a collection) from the Windows fonts folder, at the UI size; merged into the
// last one (for the glyphs it lacks) if merge; without the backslash and tilde if jis_roman.
// nullptr if the file isn't there.
static ImFont* add_font_file(const char* name, int face, bool merge, bool jis_roman)
{
    std::string folder = file_windows_folder();
    if (folder.empty())
    {
        return nullptr;
    }
    std::string path = folder + "Fonts\\" + name;
    std::vector<wchar_t> wide_path;
    if (!utf8_to_wide(path, wide_path) ||
        GetFileAttributesW(wide_path.data()) == INVALID_FILE_ATTRIBUTES)
    {
        log_warning("font %s not found", name);
        return nullptr;
    }
    ImFontConfig config;
    config.MergeMode = merge;
    config.FontNo = face;
    config.GlyphExcludeRanges = jis_roman ? JIS_ROMAN_GLYPHS : nullptr;
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), UI_FONT_SIZE, &config);
}

// The icon font, merged into the last font. It is a resource in the exe (gui.rc); the atlas
// reads it in place.
static void merge_icon_font()
{
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(RESOURCE_ICON_FONT), RT_RCDATA);
    HGLOBAL loaded = resource != nullptr ? LoadResource(nullptr, resource) : nullptr;
    void* font_data = loaded != nullptr ? LockResource(loaded) : nullptr;
    DWORD font_size = resource != nullptr ? SizeofResource(nullptr, resource) : 0;
    if (font_data == nullptr || font_size == 0)
    {
        log_warning("the icon font resource is missing; toolbar icons won't show");
        return;
    }
    ImFontConfig icons;
    icons.MergeMode = true;
    icons.FontDataOwnedByAtlas = false;  // resource memory, never freed
    icons.GlyphMinAdvanceX = ICON_WIDTH; // same width for every icon, so buttons line up
    icons.GlyphOffset.y = ICON_OFFSET_Y;
    ImGui::GetIO().Fonts->AddFontFromMemoryTTF(font_data, (int)font_size, ICON_SIZE, &icons);
}

// The current theme's font for the next frames.
static void use_theme_font()
{
    ImFont* font = gui.fonts[(int)theme_colors().font];
    ImGui::GetIO().FontDefault = font != nullptr ? font : gui.fonts[(int)ThemeFont::SEGOE];
}

// Sizes are scaled once into the style, so a new scale starts from a fresh style.
static void apply_style(float dpi_scale)
{
    theme_apply(theme_current(), dpi_scale);
}

static void run_frame()
{
    std::vector<std::string> files;
    files.swap(gui.pending_files);
    for (const std::string& path : files)
    {
        if (is_stamps_file(path))
        {
            import_stamps(path);
        }
        else
        {
            open_file(path);
        }
    }
    if (gui.tools.export_request)
    {
        gui.tools.export_request = false;
        export_stamps();
    }
    close_queued_tabs();

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    if (gui.test_escape && gui.frames_drawn == TEST_PRESS_FRAME)
    {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    }
    if (gui.test_escape && gui.frames_drawn == TEST_PRESS_FRAME + 1)
    {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    }
    DocumentTab* stress_tab = active_tab();
    if (gui.undo_stress.running && stress_tab != nullptr)
    {
        undo_stress_input(gui.undo_stress, *stress_tab, gui.tools);
    }
    if (gui.test_mouse)
    {
        ImGuiIO& io = ImGui::GetIO();
        // --test-drag: from the start point to the end over TEST_DRAG_FRAMES after the press.
        float t = 0.0f;
        if (gui.test_drag)
        {
            t = (float)(gui.frames_drawn - TEST_PRESS_FRAME) / (float)TEST_DRAG_FRAMES;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        }
        io.AddMousePosEvent(gui.test_mouse_x + (gui.test_drag_x - gui.test_mouse_x) * t,
                            gui.test_mouse_y + (gui.test_drag_y - gui.test_mouse_y) * t);
        // Pressed once the pages are laid out, as a person's click would be.
        bool released =
            gui.test_drop && gui.frames_drawn > TEST_PRESS_FRAME + TEST_DRAG_FRAMES + 2;
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, gui.test_mouse_down &&
                                                          gui.frames_drawn >= TEST_PRESS_FRAME &&
                                                          !released);
    }
    ImGui::NewFrame();

    handle_shortcuts();

    // One full-window ImGui window: menu bar, toolbar, tabs with their page views, status bar.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    // NoScrollWithMouse: the page view uses the wheel to zoom, and Dear ImGui passes a wheel a
    // window doesn't use on to the window around it. The main window is a few pixels taller
    // than its content area (item spacing after the status bar), so it would scroll and shake
    // the toolbar and tabs.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar |
                             ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoScrollWithMouse;
    // Room above the menus. Dear ImGui has no public setting for it; this is what
    // BeginMainMenuBar does for its safe area.
    ImGuiContext* context = ImGui::GetCurrentContext();
    context->NextWindowData.MenuBarOffsetMinVal = ImVec2(0.0f, TITLE_TOP_PADDING * gui.dpi_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("main", nullptr, flags);
    ImGui::PopStyleVar();
    context->NextWindowData.MenuBarOffsetMinVal = ImVec2(0.0f, 0.0f);

    draw_menu();
    draw_toolbar();
    float status_height = ImGui::GetFrameHeight();
    ImVec2 available = ImGui::GetContentRegionAvail();
    // The stamps panel, or folded a strip just wide enough for its unfold button.
    bool collapsed = tools_stamps_panel_collapsed(gui.tools);
    float strip_padding = STAMPS_STRIP_PADDING * gui.dpi_scale;
    float panel_width = collapsed ? ImGui::GetFrameHeight() + 2.0f * strip_padding
                                  : STAMPS_PANEL_WIDTH * gui.dpi_scale;
    float documents_width = available.x - panel_width;
    ImGui::BeginChild("documents", ImVec2(documents_width, available.y - status_height));
    draw_tabs();
    ImGui::EndChild();
    ImGui::SameLine(0.0f, 0.0f);
    if (collapsed)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(strip_padding, strip_padding));
    }
    ImGui::BeginChild("stamps panel", ImVec2(panel_width, available.y - status_height),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    if (collapsed)
    {
        ImGui::PopStyleVar();
    }
    tools_draw_stamps_panel(gui.tools, gui.device, gui.dpi_scale);
    ImGui::EndChild();
    draw_status_bar(status_height);
    draw_dialogs();
    tools_draw_dialogs(gui.tools);

    ImGui::End();

    DocumentTab* tab = active_tab();
    if (tab != nullptr)
    {
        editor_draw_properties(*tab, gui.tools);
    }

    ImGui::Render();

    const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    gui.context->OMSetRenderTargets(1, &gui.render_target, nullptr);
    gui.context->ClearRenderTargetView(gui.render_target, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    gui.frames_drawn++;
    if (!gui.screenshot_path.empty() && gui.frames_drawn == gui.screenshot_frames)
    {
        save_screenshot();
        gui.quit_confirmed = true;
        PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
    }

    HRESULT result = gui.swap_chain->Present(1, 0); // vsync
    gui.occluded = result == DXGI_STATUS_OCCLUDED;
}

static DocumentTab* active_tab()
{
    if (gui.active < 0 || gui.active >= (int)gui.tabs.size())
    {
        return nullptr;
    }
    return &gui.tabs[(size_t)gui.active];
}

// Only the selected tab is drawn, so only it can still be rendering.
static bool any_busy()
{
    DocumentTab* tab = active_tab();
    return tab != nullptr && tab->viewer.busy;
}

static bool any_unsaved()
{
    for (const DocumentTab& tab : gui.tabs)
    {
        if (tab.dirty)
        {
            return true;
        }
    }
    return false;
}

// The title row: the app icon (a red seal with the stamp, like the exe's icon), the menus,
// and the window buttons on the right. Empty parts of it drag the window (WM_NCHITTEST).
static void draw_menu()
{
    if (!ImGui::BeginMenuBar())
    {
        return;
    }

    float height = ImGui::GetFrameHeight(); // the menus' row, under the top padding
    ImVec2 top_left = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    float icon_size = height;
    ImVec2 center(top_left.x + icon_size / 2.0f, top_left.y + icon_size / 2.0f);
    draw->AddCircleFilled(center, icon_size * TITLE_ICON_RADIUS, TITLE_ICON_COLOR);
    ImVec2 glyph = ImGui::CalcTextSize(ICON_STAMP);
    draw->AddText(ImVec2(center.x - glyph.x / 2.0f, center.y - glyph.y / 2.0f), IM_COL32_WHITE,
                  ICON_STAMP);
    ImGui::Dummy(ImVec2(icon_size, icon_size));
    gui.title_menus_top = top_left.y - ImGui::GetWindowPos().y;
    gui.title_height = gui.title_menus_top + height; // the whole row, for the window buttons

    DocumentTab* tab = active_tab();
    bool open = tab != nullptr && tab->viewer.open;
    if (ImGui::BeginMenu("File"))
    {
        if (ImGui::IsWindowAppearing())
        {
            drop_missing_recent_files();
        }
        if (ImGui::MenuItem("Open...", "Ctrl+O"))
        {
            open_file_dialog();
        }
        if (ImGui::MenuItem("Save", "Ctrl+S", false, open))
        {
            save_tab(*tab, false);
        }
        if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S", false, open))
        {
            save_tab(*tab, true);
        }
        if (ImGui::MenuItem("Close", "Ctrl+W", false, open))
        {
            request_close_tab(gui.active);
        }
        draw_recent_files();
        ImGui::Separator();
        if (ImGui::MenuItem("Import Stamps..."))
        {
            std::string path;
            if (ask_open_file(STAMPS_FILTER, path))
            {
                import_stamps(path);
            }
        }
        if (ImGui::MenuItem("Export Stamps...", nullptr, false, !gui.tools.stamps.empty()))
        {
            tools_begin_export(gui.tools);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit", "Alt+F4"))
        {
            PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Edit", open))
    {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, editor_can_undo(*tab)))
        {
            editor_undo(*tab);
        }
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, editor_can_redo(*tab)))
        {
            editor_redo(*tab);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del"))
        {
            editor_delete_selected(*tab);
        }
        ImGui::Separator();
        ImGui::MenuItem("Allow editing existing markups", nullptr, &tab->allow_editing);
        if (ImGui::MenuItem("Add Blank Page"))
        {
            editor_insert_blank_page(*tab, (size_t)std::max(tab->viewer.current_page, 0));
        }
        ImGui::SetItemTooltip("After the current page, same size and orientation; saved with "
                              "the file");
        // Only for a selection; an open window can always be closed from here.
        bool can_show = gui.tools.show_properties || editor_selected_count(*tab) > 0;
        if (ImGui::MenuItem("Properties", nullptr, gui.tools.show_properties, can_show))
        {
            if (gui.tools.show_properties)
            {
                gui.tools.show_properties = false;
            }
            else
            {
                editor_open_properties(*tab, gui.tools);
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools"))
    {
        struct ToolItem
        {
            const char* label;
            Tool tool;
        };
        const ToolItem items[] = { { "Select", Tool::SELECT },    { "Hand", Tool::HAND },
                                   { "Text", Tool::TEXT },        { "Date", Tool::DATE },
                                   { "Line", Tool::LINE },        { "Pen", Tool::PEN },
                                   { "Snapshot", Tool::SNAPSHOT } };
        for (const ToolItem& item : items)
        {
            if (ImGui::MenuItem(item.label, nullptr, gui.tools.tool == item.tool))
            {
                tools_select(gui.tools, item.tool);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Signature..."))
        {
            tools_new_signature(gui.tools);
        }
        if (ImGui::MenuItem("Settings..."))
        {
            gui.tools.show_settings = true;
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View", open))
    {
        Viewer& viewer = tab->viewer;
        if (ImGui::MenuItem("Zoom In", "Ctrl+="))
        {
            viewer.zoom_request = ZoomRequest::STEP_IN;
        }
        if (ImGui::MenuItem("Zoom Out", "Ctrl+-"))
        {
            viewer.zoom_request = ZoomRequest::STEP_OUT;
        }
        if (ImGui::MenuItem("Actual Size", nullptr))
        {
            viewer.zoom_request = ZoomRequest::ACTUAL_SIZE;
        }
        if (ImGui::MenuItem("Fit Width", nullptr))
        {
            viewer.zoom_request = ZoomRequest::FIT_WIDTH;
        }
        if (ImGui::MenuItem("Fit Page", nullptr))
        {
            viewer.zoom_request = ZoomRequest::FIT_PAGE;
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Go", open))
    {
        Viewer& viewer = tab->viewer;
        int count = (int)viewer.document.pages.size();
        if (ImGui::MenuItem("Previous Page", "Page Up", false, viewer.current_page > 0))
        {
            viewer.page_request = viewer.current_page - 1;
        }
        if (ImGui::MenuItem("Next Page", "Page Down", false, viewer.current_page + 1 < count))
        {
            viewer.page_request = viewer.current_page + 1;
        }
        if (ImGui::MenuItem("First Page", "Home"))
        {
            viewer.page_request = 0;
        }
        if (ImGui::MenuItem("Last Page", "End"))
        {
            viewer.page_request = count - 1;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help"))
    {
        if (ImGui::MenuItem("About Hanko"))
        {
            gui.show_about = true;
        }
        ImGui::EndMenu();
    }
    gui.title_menus_end = ImGui::GetCursorScreenPos().x;

    draw_title();
    draw_window_buttons();
    ImGui::EndMenuBar();
}

// The theme's name for the app, if it has one (e.g. はんこ), in the middle of the title row in
// its accent colour. Only drawn, so the row still drags the window there.
static void draw_title()
{
    const char* title = theme_colors().title;
    if (title[0] == '\0')
    {
        return;
    }
    ImVec2 size = ImGui::CalcTextSize(title);
    float middle = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() / 2.0f;
    float left = std::max(middle - size.x / 2.0f, gui.title_menus_end);
    float top = ImGui::GetWindowPos().y + gui.title_menus_top +
                (ImGui::GetFrameHeight() - size.y) / 2.0f; // in line with the menus
    ImGui::GetWindowDrawList()->AddText(ImVec2(left, top), theme_colors().accent, title);
}

// Minimize, maximize (or restore) and close, at the right end of the title row, the size of
// Windows' own. Only drawn here: Windows reports their clicks (see window_proc).
static void draw_window_buttons()
{
    float height = gui.title_height;
    float width = WINDOW_BUTTON_WIDTH * gui.dpi_scale;
    float left = ImGui::GetWindowPos().x;
    float right = left + ImGui::GetWindowWidth();
    float top = ImGui::GetWindowPos().y;
    gui.title_button_width = width;
    gui.title_buttons_start = std::max(right - 3.0f * width, gui.title_menus_end);

    bool maximized = IsZoomed(gui.hwnd) != 0;
    const WPARAM codes[3] = { HTMINBUTTON, HTMAXBUTTON, HTCLOSE };
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(ImVec2(left, top), ImVec2(right, top + height), false);
    ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    float half = WINDOW_GLYPH_SIZE * gui.dpi_scale / 2.0f;
    float thickness = std::fmax(1.0f, gui.dpi_scale);
    for (int i = 0; i < 3; i++)
    {
        ImVec2 min(gui.title_buttons_start + (float)i * width, top);
        ImVec2 max(min.x + width, top + height);
        if (gui.hovered_button == codes[i])
        {
            ImU32 hover =
                codes[i] == HTCLOSE ? CLOSE_BUTTON_HOVER : theme_colors().window_button_hover;
            draw->AddRectFilled(min, max, hover);
        }

        // Thin line glyphs like Windows' own: a dash, a square (two when maximized), an X.
        float x = std::floor((min.x + max.x) / 2.0f) + 0.5f;
        float y = std::floor((min.y + max.y) / 2.0f) + 0.5f;
        if (i == 0)
        {
            draw->AddLine(ImVec2(x - half, y), ImVec2(x + half, y), color, thickness);
        }
        else if (i == 1 && !maximized)
        {
            draw->AddRect(ImVec2(x - half, y - half), ImVec2(x + half, y + half), color, 0.0f, 0,
                          thickness);
        }
        else if (i == 1)
        {
            float shift = half * WINDOW_RESTORE_SHIFT;
            draw->AddRect(ImVec2(x - half, y - half + shift), ImVec2(x + half - shift, y + half),
                          color, 0.0f, 0, thickness);
            draw->AddLine(ImVec2(x - half + shift, y - half + shift),
                          ImVec2(x - half + shift, y - half), color, thickness);
            draw->AddLine(ImVec2(x - half + shift, y - half), ImVec2(x + half, y - half), color,
                          thickness);
            draw->AddLine(ImVec2(x + half, y - half), ImVec2(x + half, y + half - shift), color,
                          thickness);
            draw->AddLine(ImVec2(x + half, y + half - shift),
                          ImVec2(x + half - shift, y + half - shift), color, thickness);
        }
        else
        {
            draw->AddLine(ImVec2(x - half, y - half), ImVec2(x + half, y + half), color,
                          thickness);
            draw->AddLine(ImVec2(x - half, y + half), ImVec2(x + half, y - half), color,
                          thickness);
        }
    }
    draw->PopClipRect();
}

static bool is_window_button(WPARAM hit)
{
    return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE;
}

static void press_window_button(WPARAM hit)
{
    if (hit == HTMINBUTTON)
    {
        ShowWindow(gui.hwnd, SW_MINIMIZE);
    }
    else if (hit == HTMAXBUTTON)
    {
        ShowWindow(gui.hwnd, IsZoomed(gui.hwnd) ? SW_RESTORE : SW_MAXIMIZE);
    }
    else if (hit == HTCLOSE)
    {
        PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
    }
}

// WM_NCCALCSIZE: the client area covers the title bar; the side and bottom borders stay (they
// resize, and Windows draws the shadow around them). Maximized, the window's frame hangs off
// the screen, so the top is moved down by the frame's thickness to keep the title row visible.
static LRESULT calculate_client_area(HWND hwnd, WPARAM wparam, LPARAM lparam)
{
    if (!wparam)
    {
        return DefWindowProcW(hwnd, WM_NCCALCSIZE, wparam, lparam);
    }
    NCCALCSIZE_PARAMS* parameters = (NCCALCSIZE_PARAMS*)lparam;
    LONG original_top = parameters->rgrc[0].top;
    LRESULT result = DefWindowProcW(hwnd, WM_NCCALCSIZE, wparam, lparam);
    if (result != 0)
    {
        return result;
    }
    parameters->rgrc[0].top = original_top;
    if (IsZoomed(hwnd))
    {
        UINT dpi = GetDpiForWindow(hwnd);
        parameters->rgrc[0].top += GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
                                   GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        leave_room_for_taskbar(hwnd, parameters->rgrc[0]);
    }
    return 0;
}

// A maximized window that fills its whole monitor counts as full screen, and an auto-hide
// taskbar on that monitor would then never slide out: leave it one pixel on its edge.
static void leave_room_for_taskbar(HWND hwnd, RECT& client)
{
    APPBARDATA state = { sizeof(state) };
    if ((SHAppBarMessage(ABM_GETSTATE, &state) & ABS_AUTOHIDE) == 0)
    {
        return;
    }
    MONITORINFO monitor = { sizeof(monitor) };
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
    {
        return;
    }
    const UINT edges[4] = { ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM };
    for (UINT edge : edges)
    {
        APPBARDATA bar = { sizeof(bar) };
        bar.uEdge = edge;
        bar.rc = monitor.rcMonitor;
        if (SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar) == 0)
        {
            continue;
        }
        switch (edge)
        {
            case ABE_LEFT:
                client.left += 1;
                break;
            case ABE_TOP:
                client.top += 1;
                break;
            case ABE_RIGHT:
                client.right -= 1;
                break;
            default:
                client.bottom -= 1;
                break;
        }
    }
}

// WM_NCHITTEST: what Windows should do with the mouse at a point. The borders are Windows'
// own; in the title row, the window buttons are Windows' (so Windows 11 shows its snap
// layouts on maximize), and the icon and the empty space after the menus drag the window. A
// thin band at the top resizes, as the title bar did.
static LRESULT title_hit_test(HWND hwnd, LPARAM lparam)
{
    LRESULT hit = DefWindowProcW(hwnd, WM_NCHITTEST, 0, lparam);
    if (hit != HTCLIENT)
    {
        return hit;
    }
    POINT point = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
    ScreenToClient(hwnd, &point);
    float x = (float)point.x;
    float y = (float)point.y;
    if (y >= gui.title_height)
    {
        return HTCLIENT;
    }

    RECT client;
    GetClientRect(hwnd, &client);
    float band = TOP_RESIZE_BAND * gui.dpi_scale;
    if (!IsZoomed(hwnd) && y < band)
    {
        if (x < band * 2.0f)
        {
            return HTTOPLEFT;
        }
        if (x >= (float)client.right - band * 2.0f)
        {
            return HTTOPRIGHT;
        }
        return HTTOP;
    }
    // A floating window (Properties) over the row keeps the mouse.
    const float* floating = gui.tools.properties_rect;
    if (gui.tools.show_properties && x >= floating[0] && x < floating[2] && y >= floating[1] &&
        y < floating[3])
    {
        return HTCLIENT;
    }
    if (x >= gui.title_buttons_start)
    {
        const WPARAM codes[3] = { HTMINBUTTON, HTMAXBUTTON, HTCLOSE };
        int index = (int)((x - gui.title_buttons_start) / gui.title_button_width);
        return codes[std::min(std::max(index, 0), 2)];
    }
    // The icon and the space after the menus drag the window.
    float icon_end = gui.title_height;
    if (x < icon_end || x >= gui.title_menus_end)
    {
        return HTCAPTION;
    }
    return HTCLIENT;
}

// Buttons for the common commands, and the editing toggle.
static void draw_toolbar()
{
    DocumentTab* tab = active_tab();
    bool open = tab != nullptr && tab->viewer.open;
    ImGuiStyle& style = ImGui::GetStyle();
    // The same space above and below the buttons, so they sit in the middle of the row.
    float top = ImGui::GetCursorPosY();
    float space = style.ItemSpacing.y;
    ImGui::SetCursorPos(ImVec2(style.ItemSpacing.x, top + space));
    // Flat: buttons show a background only under the mouse or when active.
    bool flat = theme_colors().flat_toolbar;
    if (flat)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    }

    if (ImGui::Button(ICON_OPEN))
    {
        open_file_dialog();
    }
    ImGui::SetItemTooltip("Open (Ctrl+O)");
    ImGui::SameLine();
    ImGui::BeginDisabled(!open || !tab->dirty);
    if (ImGui::Button(ICON_SAVE))
    {
        save_tab(*tab, false);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Save (Ctrl+S)");

    toolbar_group_gap();
    tools_draw_toolbar(gui.tools);
    toolbar_group_gap();
    tools_draw_options(gui.tools);

    toolbar_group_gap();
    ImGui::BeginDisabled(!open);
    if (ImGui::Button(ICON_ZOOM_OUT))
    {
        tab->viewer.zoom_request = ZoomRequest::STEP_OUT;
    }
    ImGui::SetItemTooltip("Zoom out (or the mouse wheel)");
    ImGui::SameLine();
    ImGui::Text("%d%%", open ? viewer_zoom_percent(tab->viewer) : 100);
    ImGui::SameLine();
    if (ImGui::Button(ICON_ZOOM_IN))
    {
        tab->viewer.zoom_request = ZoomRequest::STEP_IN;
    }
    ImGui::SetItemTooltip("Zoom in (or the mouse wheel)");
    ImGui::SameLine();
    if (ImGui::Button(ICON_FIT_WIDTH))
    {
        tab->viewer.zoom_request = ZoomRequest::FIT_WIDTH;
    }
    ImGui::SetItemTooltip("Fit width");

    toolbar_group_gap();
    if (flat)
    {
        // The checkbox keeps its edge, so its box shows on light themes.
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    bool unused = false;
    bool* allow = open ? &tab->allow_editing : &unused;
    ImGui::Checkbox("Edit existing", allow);
    ImGui::SetItemTooltip(
        "Allow moving, resizing and deleting markups that were already in the "
        "file.\nOff: they stay as they are; new markups can still be placed and changed.");
    ImGui::EndDisabled();
    ImGui::SetCursorPosY(top + space + ImGui::GetFrameHeight() + space);
}

// The space between toolbar groups; flat toolbars get a thin divider in it.
static void toolbar_group_gap()
{
    float gap = TOOLBAR_GROUP_GAP * gui.dpi_scale;
    ImGui::SameLine(0.0f, gap);
    if (!theme_colors().flat_toolbar)
    {
        return;
    }
    ImVec2 at = ImGui::GetCursorScreenPos();
    float x = std::floor(at.x - gap / 2.0f) + 0.5f;
    float inset = ImGui::GetStyle().FramePadding.y;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, at.y + inset),
                                        ImVec2(x, at.y + ImGui::GetFrameHeight() - inset),
                                        ImGui::GetColorU32(ImGuiCol_Separator));
}

static void draw_tabs()
{
    if (gui.tabs.empty())
    {
        Viewer empty;
        viewer_begin(empty, gui.device);
        return;
    }

    // The list of open files, a button at the right end of the tab row. The row is made
    // narrower to leave room for it: Dear ImGui sizes a tab bar to the work rectangle when it
    // begins, and has no public setting for that.
    float list_width = ImGui::GetFrameHeight();
    draw_tab_list_button(list_width);
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    float work_right = window->WorkRect.Max.x;
    window->WorkRect.Max.x -= list_width;
    bool bar = ImGui::BeginTabBar("tabs", ImGuiTabBarFlags_AutoSelectNewTabs |
                                              ImGuiTabBarFlags_FittingPolicyScroll);
    window->WorkRect.Max.x = work_right;
    if (!bar)
    {
        return;
    }
    int close_index = -1;
    for (size_t i = 0; i < gui.tabs.size(); i++)
    {
        DocumentTab& tab = gui.tabs[i];
        std::string label = editor_short_title(tab) + "###tab" + std::to_string(tab.id);
        bool keep = true;
        ImGuiTabItemFlags flags = gui.select_tab == (int)i ? ImGuiTabItemFlags_SetSelected : 0;
        bool open = ImGui::BeginTabItem(label.c_str(), &keep, flags);
        ImGui::SetItemTooltip("%s", editor_file_name(tab).c_str());
        draw_tab_menu((int)i);
        if (open)
        {
            if (gui.active != (int)i)
            {
                gui.active = (int)i;
            }
            editor_draw(tab, gui.tools, gui.device);
            ImGui::EndTabItem();
        }
        if (!keep)
        {
            close_index = (int)i;
        }
    }
    gui.select_tab = -1;
    ImGui::EndTabBar();
    if (close_index >= 0)
    {
        request_close_tab(close_index);
    }
}

static void draw_status_bar(float height)
{
    DocumentTab* tab = active_tab();
    ImGui::BeginChild("status", ImVec2(0.0f, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPosX(ImGui::GetStyle().ItemSpacing.x);
    if (tab != nullptr && tab->viewer.open)
    {
        const Viewer& viewer = tab->viewer;
        int selected = editor_selected_count(*tab);
        ImGui::Text("Page %d of %d", viewer.current_page + 1, (int)viewer.document.pages.size());
        ImGui::SameLine(0.0f, STATUS_GAP);
        ImGui::Text("%d%%", viewer_zoom_percent(viewer));
        ImGui::SameLine(0.0f, STATUS_GAP);
        ImGui::Text("%zu markups, %d selected", tab->markups.size(), selected);
        ImGui::SameLine(0.0f, STATUS_GAP);
        ImGui::TextUnformatted(tab->allow_editing ? "editing existing markups allowed"
                                                  : "existing markups read-only");
        ImGui::SameLine(0.0f, STATUS_GAP);
        ImGui::TextUnformatted(editor_file_name(*tab).c_str());
    }
    else
    {
        ImGui::TextUnformatted("No document");
    }
    ImGui::EndChild();
}

// Error messages, and the questions about unsaved changes.
static void draw_dialogs()
{
    if (gui.show_about)
    {
        ImGui::OpenPopup(ABOUT_TITLE);
        gui.show_about = false;
    }
    if (ImGui::BeginPopupModal(ABOUT_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::Text(APP_NAME_TEXT " " VERSION_TEXT);
        ImGui::TextUnformatted(
            "Stamps, initials and signatures on PDFs, as standard annotations.");
        ImGui::Spacing();
        ImGui::TextDisabled(
            "UI: Dear ImGui (MIT). Toolbar icons: Font Awesome Free (SIL OFL 1.1).");
        ImGui::TextDisabled("Settings and stamps: %s", file_app_data_folder().c_str());
        ImGui::Spacing();
        bool key_close =
            !ImGui::IsWindowAppearing() && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                                            ImGui::IsKeyPressed(ImGuiKey_Enter, false));
        if (ImGui::Button("OK") || key_close)
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (gui.show_error)
    {
        ImGui::OpenPopup(ERROR_TITLE);
        gui.show_error = false;
    }
    if (ImGui::BeginPopupModal(ERROR_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted(gui.error_message.c_str());
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (gui.close_tab_request >= 0)
    {
        ImGui::OpenPopup(CLOSE_TITLE);
    }
    if (ImGui::BeginPopupModal(CLOSE_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        int index = gui.close_tab_request;
        if (index < 0 || index >= (int)gui.tabs.size())
        {
            gui.close_tab_request = -1;
            ImGui::CloseCurrentPopup();
        }
        else
        {
            DocumentTab& tab = gui.tabs[(size_t)index];
            ImGui::Text("%s has unsaved changes.", editor_file_name(tab).c_str());
            if (ImGui::Button("Save"))
            {
                if (save_tab(tab, false))
                {
                    close_tab(index);
                }
                else
                {
                    gui.close_queue.clear();
                }
                gui.close_tab_request = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Don't save"))
            {
                close_tab(index);
                gui.close_tab_request = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                gui.close_tab_request = -1;
                gui.close_queue.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    if (gui.quit_request)
    {
        ImGui::OpenPopup(QUIT_TITLE);
        gui.quit_request = false;
    }
    if (ImGui::BeginPopupModal(QUIT_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("Some documents have unsaved changes.");
        if (ImGui::Button("Save all"))
        {
            bool saved = true;
            for (DocumentTab& tab : gui.tabs)
            {
                saved = saved && (!tab.dirty || save_tab(tab, false));
            }
            ImGui::CloseCurrentPopup();
            if (saved)
            {
                gui.quit_confirmed = true;
                PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't save"))
        {
            ImGui::CloseCurrentPopup();
            gui.quit_confirmed = true;
            PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

static void handle_shortcuts()
{
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
    {
        return;
    }
    tools_handle_keys(gui.tools);
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O))
    {
        open_file_dialog();
    }
    DocumentTab* tab = active_tab();
    if (tab == nullptr || !tab->viewer.open)
    {
        return;
    }

    Viewer& viewer = tab->viewer;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S))
    {
        save_tab(*tab, true);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S))
    {
        save_tab(*tab, false);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_W))
    {
        request_close_tab(gui.active);
        return;
    }
    // Undo and redo; a text field being typed in keeps them for its own text.
    if (!ImGui::GetIO().WantTextInput)
    {
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z))
        {
            editor_undo(*tab);
            return;
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y) ||
            ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z))
        {
            editor_redo(*tab);
            return;
        }
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Equal) ||
        ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_KeypadAdd))
    {
        viewer.zoom_request = ZoomRequest::STEP_IN;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Minus) ||
        ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_KeypadSubtract))
    {
        viewer.zoom_request = ZoomRequest::STEP_OUT;
    }

    int count = (int)viewer.document.pages.size();
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown) && viewer.current_page + 1 < count)
    {
        viewer.page_request = viewer.current_page + 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp) && viewer.current_page > 0)
    {
        viewer.page_request = viewer.current_page - 1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Home))
    {
        viewer.page_request = 0;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_End))
    {
        viewer.page_request = count - 1;
    }
}

// Opens a file in a new tab, or switches to its tab if it's already open.
static void open_file(const std::string& path)
{
    for (size_t i = 0; i < gui.tabs.size(); i++)
    {
        if (file_same(gui.tabs[i].viewer.path, path))
        {
            gui.select_tab = (int)i;
            remember_file(path);
            return;
        }
    }

    log_clear_last_error();
    DocumentTab tab;
    tab.id = gui.next_tab_id++;
    tab.viewer.dpi_scale = gui.dpi_scale;
    if (!editor_open(tab, path))
    {
        show_error(path + "\n\n" + log_last_error());
        return;
    }
    gui.tabs.push_back(std::move(tab));
    gui.select_tab = (int)gui.tabs.size() - 1;
    gui.active = gui.select_tab;
    remember_file(path);
}

// Puts the file at the top of the recent files. The list is read again first, so files
// opened in another Hanko window since aren't lost.
static void remember_file(const std::string& path)
{
    if (!gui.remember_files)
    {
        return;
    }
    std::string list = recent_path();
    recent_load(list, gui.recent_files);
    recent_add(gui.recent_files, path);
    recent_save(list, gui.recent_files);
}

// The recent files in the File menu itself, numbered, each by name with its folder in a
// tooltip. Nothing when the list is empty.
static void draw_recent_files()
{
    if (gui.recent_files.empty())
    {
        return;
    }
    ImGui::Separator();
    std::string chosen;
    for (size_t i = 0; i < gui.recent_files.size(); i++)
    {
        const std::string& path = gui.recent_files[i];
        size_t slash = path.find_last_of("\\/");
        std::string label = std::to_string(i + 1) + "  " +
                            (slash == std::string::npos ? path : path.substr(slash + 1)) +
                            "##recent" + std::to_string(i);
        if (ImGui::MenuItem(label.c_str()))
        {
            chosen = path;
        }
        ImGui::SetItemTooltip("%s", path.c_str());
    }
    if (!chosen.empty())
    {
        open_recent(chosen);
    }
}

// Takes files that are no longer there (deleted, moved, renamed) off the recent list: at
// startup and each time the File menu opens.
static void drop_missing_recent_files()
{
    size_t before = gui.recent_files.size();
    for (size_t i = gui.recent_files.size(); i > 0; i--)
    {
        if (!file_exists(gui.recent_files[i - 1]))
        {
            log_info("recent file gone, taken off the list: %s", gui.recent_files[i - 1].c_str());
            gui.recent_files.erase(gui.recent_files.begin() + (ptrdiff_t)(i - 1));
        }
    }
    if (gui.recent_files.size() != before && gui.remember_files)
    {
        recent_save(recent_path(), gui.recent_files);
    }
}

// Opens a file from the recent list; one that no longer exists is taken off it instead.
static void open_recent(std::string path)
{
    if (!file_exists(path))
    {
        if (gui.remember_files)
        {
            recent_remove(gui.recent_files, path);
            recent_save(recent_path(), gui.recent_files);
        }
        show_error(path + "\n\nThis file no longer exists. It was taken off the recent list.");
        return;
    }
    open_file(path);
}

// Saves the tab to its file, or asks for a new file first (Save As). Shows an error and
// returns false if saving fails or is cancelled.
static bool save_tab(DocumentTab& tab, bool choose_file)
{
    editor_finish_input(tab, gui.tools);
    std::string path = tab.viewer.path;
    if (choose_file && !save_file_dialog(path))
    {
        return false;
    }
    for (const DocumentTab& other : gui.tabs)
    {
        if (&other != &tab && file_same(other.viewer.path, path))
        {
            show_error("Can't save as " + path +
                       "\n\nThat file is open in another tab. Close that tab first.");
            return false;
        }
    }

    log_clear_last_error();
    if (!editor_save(tab, path))
    {
        show_error("Can't save " + path + "\n\n" + log_last_error());
        return false;
    }
    if (choose_file)
    {
        remember_file(path); // Save As: the new file is the one to come back to
    }
    return true;
}

// Closing a tab with unsaved changes asks first.
static void request_close_tab(int index)
{
    if (index < 0 || index >= (int)gui.tabs.size())
    {
        return;
    }
    if (gui.tabs[(size_t)index].dirty)
    {
        gui.close_tab_request = index;
        return;
    }
    close_tab(index);
}

// Closes the queued tabs (Close Others / Close All) until one has unsaved changes; that one
// waits for its question to be answered. Between frames, so no tab is closed while drawn.
static void close_queued_tabs()
{
    while (!gui.close_queue.empty() && gui.close_tab_request < 0)
    {
        int id = gui.close_queue.front();
        gui.close_queue.erase(gui.close_queue.begin());
        for (size_t i = 0; i < gui.tabs.size(); i++)
        {
            if (gui.tabs[i].id == id)
            {
                request_close_tab((int)i);
                break;
            }
        }
    }
}

// The ⌄ button at the right end of the tab row and its list of every open file; picking one
// selects its tab. Leaves the cursor where it was, for the tab row.
static void draw_tab_list_button(float width)
{
    ImVec2 start = ImGui::GetCursorScreenPos();
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    ImGui::SetCursorScreenPos(ImVec2(right - width, start.y));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (ImGui::Button(ICON_TAB_LIST, ImVec2(width, width)) || gui.open_tab_list)
    {
        ImGui::OpenPopup(TAB_LIST_POPUP);
        gui.open_tab_list = false;
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("All open files");
    ImVec2 below(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y);

    ImGui::SetNextWindowPos(below, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    if (ImGui::BeginPopup(TAB_LIST_POPUP))
    {
        for (size_t i = 0; i < gui.tabs.size(); i++)
        {
            DocumentTab& tab = gui.tabs[i];
            std::string label = editor_file_name(tab) + (tab.dirty ? " *" : "") + "##list" +
                                std::to_string(tab.id);
            if (ImGui::Selectable(label.c_str(), gui.active == (int)i))
            {
                gui.select_tab = (int)i;
            }
        }
        ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(start);
}

// Right click on a tab: Close, Close Others, Close All.
static void draw_tab_menu(int index)
{
    if (!ImGui::BeginPopupContextItem())
    {
        return;
    }
    if (ImGui::MenuItem("Close", "Ctrl+W"))
    {
        gui.close_queue = { gui.tabs[(size_t)index].id };
    }
    if (ImGui::MenuItem("Close Others", nullptr, false, gui.tabs.size() > 1))
    {
        queue_close_others(index);
    }
    if (ImGui::MenuItem("Close All"))
    {
        queue_close_all();
    }
    ImGui::EndPopup();
}

// Every tab but this one, to be closed one at a time.
static void queue_close_others(int index)
{
    gui.close_queue.clear();
    for (size_t i = 0; i < gui.tabs.size(); i++)
    {
        if ((int)i != index)
        {
            gui.close_queue.push_back(gui.tabs[i].id);
        }
    }
}

// Every tab, to be closed one at a time.
static void queue_close_all()
{
    gui.close_queue.clear();
    for (const DocumentTab& tab : gui.tabs)
    {
        gui.close_queue.push_back(tab.id);
    }
}

// The selected tab stays selected; closing the selected tab selects its neighbour.
static void close_tab(int index)
{
    editor_close(gui.tabs[(size_t)index]);
    gui.tabs.erase(gui.tabs.begin() + index);
    if (index < gui.active)
    {
        gui.active--;
    }
    if (gui.active >= (int)gui.tabs.size())
    {
        gui.active = (int)gui.tabs.size() - 1;
    }
    gui.select_tab = gui.active;
}

static void show_error(const std::string& message)
{
    gui.error_message = message;
    gui.show_error = true;
}

// The standard Windows open dialog, PDFs only.
static void open_file_dialog()
{
    std::string path;
    if (ask_open_file(PDF_OPEN_FILTER, path))
    {
        open_file(path);
    }
}

// Reads a stamps file and opens the Import window for it, or shows why it can't.
static void import_stamps(const std::string& path)
{
    log_clear_last_error();
    std::vector<Stamp> stamps;
    if (!stamps_import(path, stamps))
    {
        show_error("Can't import stamps from " + path + "\n\n" + log_last_error());
        return;
    }
    log_info("read %zu stamps from %s", stamps.size(), path.c_str());
    tools_begin_import(gui.tools, path, stamps);
}

// The stamps chosen in the Export window, into a file the person picks.
static void export_stamps()
{
    std::vector<Stamp> stamps;
    tools_export_choice(gui.tools, stamps);
    std::string path = STAMPS_EXPORT_NAME;
    if (stamps.empty() || !ask_save_file(STAMPS_FILTER, STAMPS_EXTENSION_WIDE, path))
    {
        return;
    }
    log_clear_last_error();
    if (!stamps_export(path, stamps))
    {
        show_error("Can't export stamps to " + path + "\n\n" + log_last_error());
        return;
    }
    log_info("exported %zu stamps to %s", stamps.size(), path.c_str());
}

// True for a file whose name ends in .hanko-stamps.
static bool is_stamps_file(const std::string& path)
{
    std::string ending = std::string(".") + STAMPS_EXPORT_EXTENSION;
    if (path.size() < ending.size())
    {
        return false;
    }
    std::string tail = path.substr(path.size() - ending.size());
    for (char& c : tail)
    {
        c = (char)tolower((unsigned char)c);
    }
    return tail == ending;
}

// The standard Windows open dialog with filter. False if cancelled.
static bool ask_open_file(const wchar_t* filter, std::string& path)
{
    std::vector<wchar_t> file_name(DIALOG_PATH_BUFFER);
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gui.hwnd;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = file_name.data();
    dialog.nMaxFile = (DWORD)file_name.size();
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog))
    {
        return false;
    }
    return utf8_from_wide(file_name.data(), path);
}

// Save As for a PDF.
static bool save_file_dialog(std::string& path)
{
    return ask_save_file(PDF_SAVE_FILTER, L"pdf", path);
}

// The standard Windows save dialog. path is the suggested name in, the chosen one out. Returns
// false if cancelled.
static bool ask_save_file(const wchar_t* filter, const wchar_t* extension, std::string& path)
{
    std::vector<wchar_t> suggested;
    std::vector<wchar_t> file_name(DIALOG_PATH_BUFFER);
    if (utf8_to_wide(path, suggested) && suggested.size() < file_name.size())
    {
        memcpy(file_name.data(), suggested.data(), suggested.size() * sizeof(wchar_t));
    }
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gui.hwnd;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = file_name.data();
    dialog.nMaxFile = (DWORD)file_name.size();
    dialog.lpstrDefExt = extension;
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog))
    {
        return false;
    }
    return utf8_from_wide(file_name.data(), path);
}

// hanko.exe [file.pdf ...] [--zoom percent] [--page number] [--allow-editing] [--select n]
// [--test-move dx dy] [--test-delete] [--test-text x y text] [--test-date x y]
// [--test-line x0 y0 x1 y1] [--test-stamp n x y] [--test-snapshot x y width height px py]
// [--test-resize handle dx dy]
// [--test-save-stamp] [--save-as out.pdf] [--test-soak seconds] [--test-signature]
// [--theme name] [--test-settings] [--test-collapse] [--test-close-others] [--test-close-all]
// [--test-tab-list] [--test-hand x y grab] [--test-date-ghost x y] [--test-colors]
// [--test-typing x y text] [--test-stamp-dialog name]
// [--test-escape] [--test-frames n] [--test-add-page n] [--test-drag x0 y0 x1 y1]
// [--test-drag-drop x0 y0 x1 y1] [--test-scroll x y] [--test-mouse x y]
// [--test-undo n] [--test-redo n] [--test-undo-stress gestures out.pdf] [--test-recent]
// [--test-open-recent n]
// [--test-stamp-properties n] [--test-export] [--test-import file]
// [--screenshot out.bmp]. All but the file are for checking the GUI without a
// person.
static void read_command_line()
{
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr)
    {
        return;
    }

    std::vector<std::string> files; // each opens in its own tab; the last is selected
    bool close_others = false;
    int open_recent_number = 0;            // --test-open-recent n: the nth recent file
    int undo_steps = 0;                    // --test-undo n, after the placements
    int redo_steps = 0;                    // --test-redo n, after those
    std::vector<int> insert_after;         // --test-add-page n (1-based), in order
    std::vector<std::string> typing;       // --test-typing x y text
    std::string stamp_dialog_name;         // --test-stamp-dialog name
    float scroll_to[2] = { -1.0f, -1.0f }; // --test-scroll x y
    bool close_all = false;
    int zoom_percent = 0;
    int page_number = 0;
    bool allow_editing = false;
    int select_markup = 0;
    double move_x = 0.0;
    double move_y = 0.0;
    bool delete_selected = false;
    // --test-text/--test-date/--test-line/--test-stamp in order: the option, then its values.
    std::vector<std::vector<std::string>> places;
    bool save_stamp = false;
    bool signature = false;
    Handle resize_handle = Handle::NONE;
    double resize_x = 0.0;
    double resize_y = 0.0;
    std::string save_as;
    for (int i = 1; i < count; i++)
    {
        std::string argument;
        if (!utf8_from_wide(arguments[i], argument))
        {
            continue;
        }
        if (argument == "--page" && values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            page_number = atoi(number.c_str());
            i++;
            continue;
        }
        if (argument == "--test-move" && values_follow(arguments, count, i, 2))
        {
            std::string x;
            std::string y;
            utf8_from_wide(arguments[i + 1], x);
            utf8_from_wide(arguments[i + 2], y);
            move_x = atof(x.c_str());
            move_y = atof(y.c_str());
            i += 2;
            continue;
        }
        if (argument == "--test-resize" && values_follow(arguments, count, i, 3))
        {
            resize_handle = Handle::NONE;
            std::string name;
            std::string x;
            std::string y;
            utf8_from_wide(arguments[i + 1], name);
            utf8_from_wide(arguments[i + 2], x);
            utf8_from_wide(arguments[i + 3], y);
            for (const HandleName& handle : HANDLE_NAMES)
            {
                if (name == handle.name)
                {
                    resize_handle = handle.handle;
                }
            }
            if (resize_handle == Handle::NONE)
            {
                log_error("test: unknown handle \"%s\" for --test-resize", name.c_str());
            }
            resize_x = atof(x.c_str());
            resize_y = atof(y.c_str());
            i += 3;
            continue;
        }
        if (argument == "--test-soak" && values_follow(arguments, count, i, 1))
        {
            std::string seconds;
            utf8_from_wide(arguments[i + 1], seconds);
            double value = atof(seconds.c_str());
            if (std::isfinite(value) && value > 0.0 && value < MAX_SOAK_SECONDS)
            {
                gui.soak_end = GetTickCount64() + (ULONGLONG)(value * 1000.0);
            }
            else
            {
                log_warning("--test-soak needs a number of seconds, not %s", seconds.c_str());
            }
            i++;
            continue;
        }
        if (argument == "--test-hand" && values_follow(arguments, count, i, 3))
        {
            std::string values[3];
            for (int k = 0; k < 3; k++)
            {
                utf8_from_wide(arguments[i + 1 + k], values[k]);
            }
            tools_select(gui.tools, Tool::HAND);
            gui.test_mouse = true;
            gui.test_mouse_x = (float)atof(values[0].c_str());
            gui.test_mouse_y = (float)atof(values[1].c_str());
            gui.test_mouse_down = atoi(values[2].c_str()) != 0;
            i += 3;
            continue;
        }
        if (argument == "--test-date-ghost" && values_follow(arguments, count, i, 2))
        {
            std::string values[2];
            for (int k = 0; k < 2; k++)
            {
                utf8_from_wide(arguments[i + 1 + k], values[k]);
            }
            tools_select(gui.tools, Tool::DATE);
            gui.test_mouse = true;
            gui.test_mouse_x = (float)atof(values[0].c_str());
            gui.test_mouse_y = (float)atof(values[1].c_str());
            i += 2;
            continue;
        }
        if (argument == "--test-typing" && values_follow(arguments, count, i, 3))
        {
            typing.clear();
            for (int k = 1; k <= 3; k++)
            {
                std::string value;
                utf8_from_wide(arguments[i + k], value);
                typing.push_back(value);
            }
            i += 3;
            continue;
        }
        if (argument == "--test-stamp-dialog" && values_follow(arguments, count, i, 1))
        {
            utf8_from_wide(arguments[i + 1], stamp_dialog_name);
            i++;
            continue;
        }
        if (argument == "--test-frames" && values_follow(arguments, count, i, 1))
        {
            std::string frames;
            utf8_from_wide(arguments[i + 1], frames);
            gui.screenshot_frames = std::max(atoi(frames.c_str()), SCREENSHOT_FRAMES);
            i++;
            continue;
        }
        if (argument == "--test-add-page" && values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            insert_after.push_back(atoi(number.c_str()));
            i++;
            continue;
        }
        if ((argument == "--test-drag" || argument == "--test-drag-drop") &&
            values_follow(arguments, count, i, 4))
        {
            gui.test_drop = argument == "--test-drag-drop";
            float values[4] = {};
            for (int k = 0; k < 4; k++)
            {
                std::string value;
                utf8_from_wide(arguments[i + 1 + k], value);
                values[k] = (float)atof(value.c_str());
            }
            gui.test_mouse = true;
            gui.test_mouse_down = true;
            gui.test_mouse_x = values[0];
            gui.test_mouse_y = values[1];
            gui.test_drag = true;
            gui.test_drag_x = values[2];
            gui.test_drag_y = values[3];
            i += 4;
            continue;
        }
        if (argument == "--test-scroll" && values_follow(arguments, count, i, 2))
        {
            for (int k = 0; k < 2; k++)
            {
                std::string value;
                utf8_from_wide(arguments[i + 1 + k], value);
                scroll_to[k] = (float)atof(value.c_str());
            }
            i += 2;
            continue;
        }
        if (argument == "--test-mouse" && values_follow(arguments, count, i, 2))
        {
            std::string x;
            std::string y;
            utf8_from_wide(arguments[i + 1], x);
            utf8_from_wide(arguments[i + 2], y);
            gui.test_mouse = true;
            gui.test_mouse_x = (float)atof(x.c_str());
            gui.test_mouse_y = (float)atof(y.c_str());
            i += 2;
            continue;
        }
        if ((argument == "--test-undo" || argument == "--test-redo") &&
            values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            (argument == "--test-undo" ? undo_steps : redo_steps) = atoi(number.c_str());
            i++;
            continue;
        }
        if (argument == "--test-undo-stress" && values_follow(arguments, count, i, 2))
        {
            std::string number;
            utf8_from_wide(arguments[++i], number);
            gui.undo_stress_gestures = atoi(number.c_str());
            utf8_from_wide(arguments[++i], gui.undo_stress_out);
            continue;
        }
        if (argument == "--test-open-recent" && values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[++i], number);
            open_recent_number = atoi(number.c_str());
            continue;
        }
        if (argument == "--test-recent")
        {
            gui.remember_files = true;
            continue;
        }
        if (argument == "--test-escape")
        {
            gui.test_escape = true;
            continue;
        }
        if (argument == "--test-stamp-properties" && values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            tools_stamp_properties(gui.tools, atoi(number.c_str()) - 1);
            i++;
            continue;
        }
        if (argument == "--test-export")
        {
            tools_begin_export(gui.tools);
            continue;
        }
        if (argument == "--test-import" && values_follow(arguments, count, i, 1))
        {
            std::string path;
            utf8_from_wide(arguments[i + 1], path);
            import_stamps(path);
            i++;
            continue;
        }
        if (argument == "--test-colors")
        {
            gui.tools.open_colors = true;
            continue;
        }
        if (argument == "--test-tab-list")
        {
            gui.open_tab_list = true;
            continue;
        }
        if (argument == "--test-close-others")
        {
            close_others = true;
            continue;
        }
        if (argument == "--test-close-all")
        {
            close_all = true;
            continue;
        }
        if (argument == "--test-delete")
        {
            delete_selected = true;
            continue;
        }
        if (argument == "--theme" && values_follow(arguments, count, i, 1))
        {
            // For this run only; the settings file keeps its theme.
            std::string key;
            utf8_from_wide(arguments[i + 1], key);
            Theme theme = Theme::MATSURI;
            if (theme_from_key(key, theme))
            {
                gui.tools.theme_request = (int)theme;
            }
            else
            {
                log_warning("unknown theme %s", key.c_str());
            }
            i++;
            continue;
        }
        if (argument == "--test-collapse")
        {
            // Folded for this run only; the settings file isn't written.
            gui.tools.settings.stamps_panel_collapsed = true;
            continue;
        }
        if (argument == "--test-settings")
        {
            gui.tools.show_settings = true;
            continue;
        }
        if (argument == "--test-signature")
        {
            signature = true;
            continue;
        }
        if (argument == "--test-save-stamp")
        {
            save_stamp = true;
            continue;
        }
        // Placements: the option and its values, kept as text and run after opening.
        int values = argument == "--test-text"       ? 3
                     : argument == "--test-date"     ? 2
                     : argument == "--test-line"     ? 4
                     : argument == "--test-stamp"    ? 3
                     : argument == "--test-snapshot" ? 6
                                                     : -1;
        if (values > 0 && values_follow(arguments, count, i, values))
        {
            std::vector<std::string> place = { argument };
            for (int k = 1; k <= values; k++)
            {
                std::string value;
                utf8_from_wide(arguments[i + k], value);
                place.push_back(value);
            }
            places.push_back(place);
            i += values;
            continue;
        }
        if (argument == "--save-as" && values_follow(arguments, count, i, 1))
        {
            utf8_from_wide(arguments[i + 1], save_as);
            i++;
            continue;
        }
        if (argument == "--allow-editing")
        {
            allow_editing = true;
            continue;
        }
        if (argument == "--select" && values_follow(arguments, count, i, 1))
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            select_markup = atoi(number.c_str());
            i++;
            continue;
        }
        if (argument == "--zoom" && values_follow(arguments, count, i, 1))
        {
            std::string percent;
            utf8_from_wide(arguments[i + 1], percent);
            zoom_percent = atoi(percent.c_str());
            i++;
            continue;
        }
        if (argument == "--screenshot" && values_follow(arguments, count, i, 1))
        {
            utf8_from_wide(arguments[i + 1], gui.screenshot_path);
            i++;
            continue;
        }
        if (argument.rfind("--", 0) == 0)
        {
            log_warning("unknown option or missing value: %s", argument.c_str());
            continue;
        }
        files.push_back(argument);
    }
    LocalFree(arguments);

    if (signature)
    {
        test_signature();
    }
    for (const std::string& file : files)
    {
        open_file(file);
    }
    if (open_recent_number > 0 && open_recent_number <= (int)gui.recent_files.size())
    {
        open_recent(gui.recent_files[(size_t)open_recent_number - 1]);
    }
    DocumentTab* tab = active_tab();
    if (tab == nullptr)
    {
        return;
    }
    if (zoom_percent > 0)
    {
        tab->viewer.zoom_request = ZoomRequest::EXACT;
        tab->viewer.zoom_target = zoom_percent / 100.0;
    }
    if (page_number > 0)
    {
        tab->viewer.page_request = page_number - 1;
    }
    tab->allow_editing = allow_editing;
    if (select_markup > 0 && select_markup <= (int)tab->markups.size())
    {
        tab->markups[(size_t)select_markup - 1].selected = true;
        gui.tools.open_properties = true;
    }

    // The same steps a mouse drag, the Delete key and Save As take.
    if (move_x != 0.0 || move_y != 0.0)
    {
        editor_record_change(*tab);
    }
    for (EditorMarkup& markup : tab->markups)
    {
        if (markup.selected && editor_markup_editable(*tab, markup) &&
            (move_x != 0.0 || move_y != 0.0))
        {
            markup.move_x += move_x;
            markup.move_y += move_y;
            tab->dirty = true;
        }
    }
    if (delete_selected)
    {
        editor_delete_selected(*tab);
    }

    // Blank pages first, as Edit > Add Blank Page does; placements below are on page 1.
    for (int after : insert_after)
    {
        if (after < 1 || !editor_insert_blank_page(*tab, (size_t)after - 1))
        {
            log_error("test: no page %d to insert a blank page after", after);
        }
    }

    // Placements on page 1, in display points; the same calls the tools make.
    for (const std::vector<std::string>& place : places)
    {
        const std::string& option = place[0];
        // --test-text ends with its text; every other value is a number.
        size_t number_count = option == "--test-text" ? place.size() - 2 : place.size() - 1;
        std::vector<double> numbers;
        for (size_t k = 1; k <= number_count; k++)
        {
            numbers.push_back(atof(place[k].c_str()));
        }
        std::string text = option == "--test-text" ? place.back() : "";
        if (option == "--test-text" && numbers.size() >= 2)
        {
            editor_place_text(*tab, gui.tools, 0, numbers[0], numbers[1], text, "Text");
        }
        else if (option == "--test-date" && numbers.size() >= 2)
        {
            editor_place_date(*tab, gui.tools, 0, numbers[0], numbers[1]);
        }
        else if (option == "--test-line" && numbers.size() >= 4)
        {
            editor_place_line(*tab, gui.tools, 0, numbers[0], numbers[1], numbers[2], numbers[3]);
        }
        else if (option == "--test-stamp" && numbers.size() >= 3)
        {
            editor_place_stamp(*tab, gui.tools, (int)numbers[0] - 1, 0, numbers[1], numbers[2]);
        }
        else if (option == "--test-snapshot" && numbers.size() >= 6)
        {
            // Snapshot of page 1, named without asking (not saved to AppData), then placed.
            if (!editor_snapshot(*tab, gui.tools, 0, numbers[0], numbers[1], numbers[2],
                                 numbers[3]))
            {
                log_error("test: snapshot failed");
                continue;
            }
            Stamp stamp;
            stamp_from_markups("Test snapshot", gui.tools.stamp_source, gui.tools.settings,
                               time(nullptr), stamp);
            gui.tools.stamps.push_back(stamp);
            gui.tools.stamp_source.clear();
            gui.tools.naming_stamp = false;
            gui.tools.previews_scale = 0.0;
            editor_place_stamp(*tab, gui.tools, (int)gui.tools.stamps.size() - 1, 0, numbers[4],
                               numbers[5]);
        }
    }
    if (resize_handle != Handle::NONE &&
        !editor_resize_selection(*tab, gui.tools, resize_handle, resize_x, resize_y))
    {
        log_error("test: the selection has no such handle to resize with");
    }
    if (save_stamp && editor_save_selection_as_stamp(*tab, gui.tools))
    {
        // Named without asking, so the run doesn't wait for a person.
        Stamp stamp;
        stamp_from_markups("Test stamp", gui.tools.stamp_source, gui.tools.settings, time(nullptr),
                           stamp);
        gui.tools.stamps.push_back(stamp);
        gui.tools.naming_stamp = false;
        gui.tools.previews_scale = 0.0;
    }
    if (gui.undo_stress_gestures > 0)
    {
        undo_stress_start(gui.undo_stress, gui.undo_stress_gestures, gui.undo_stress_out);
    }
    // Undo and redo, as Ctrl+Z and Ctrl+Y would (before Save As below).
    for (int k = 0; k < undo_steps; k++)
    {
        editor_undo(*tab);
    }
    for (int k = 0; k < redo_steps; k++)
    {
        editor_redo(*tab);
    }

    if (!save_as.empty() && !editor_save(*tab, save_as))
    {
        log_error("test: can't save to %s", save_as.c_str());
    }

    // A scroll position in the page view (it is kept within the scrollable area).
    if (scroll_to[0] >= 0.0f)
    {
        tab->viewer.scroll_request = true;
        tab->viewer.requested_scroll_x = scroll_to[0];
        tab->viewer.requested_scroll_y = scroll_to[1];
    }

    // "Save as stamp" asking for a name, with this one typed in (not saved).
    if (!stamp_dialog_name.empty() && editor_save_selection_as_stamp(*tab, gui.tools))
    {
        snprintf(gui.tools.stamp_name, sizeof(gui.tools.stamp_name), "%s",
                 stamp_dialog_name.c_str());
    }

    // Text being typed, not yet placed, as the Text tool leaves it before Enter.
    if (typing.size() == 3)
    {
        tools_select(gui.tools, Tool::TEXT);
        tab->typing = true;
        tab->typing_focus = true;
        tab->typing_page = 0;
        tab->typing_x = atof(typing[0].c_str());
        tab->typing_y = atof(typing[1].c_str());
        snprintf(tab->typing_text, sizeof(tab->typing_text), "%s", typing[2].c_str());
    }

    // Last, so markups placed above make the tab unsaved and its question shows.
    if (close_others)
    {
        queue_close_others(gui.active);
    }
    if (close_all)
    {
        queue_close_all();
    }
}

// One Hanko at a time. The first launch takes the mutex and its window becomes the one others
// hand files to. A later launch with only files (Explorer's Open with, a double-click) sends
// them, made absolute, to that window and returns true: it should exit. Launches with test
// options always run on their own, so checks never land in a person's window.
static bool hand_to_running_hanko()
{
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr)
    {
        return false;
    }
    bool options = false;
    std::vector<wchar_t> files; // each path ends with a 0
    for (int i = 1; i < count; i++)
    {
        const wchar_t* argument = arguments[i];
        if (argument[0] == L'-' && argument[1] == L'-')
        {
            options = true;
            continue;
        }
        // The running Hanko has its own current folder, so relative paths are resolved here.
        DWORD len = GetFullPathNameW(argument, 0, nullptr, nullptr);
        std::vector<wchar_t> full((size_t)len + 1);
        if (len == 0 || GetFullPathNameW(argument, len + 1, full.data(), nullptr) == 0)
        {
            continue;
        }
        files.insert(files.end(), full.data(), full.data() + wcslen(full.data()) + 1);
    }
    LocalFree(arguments);

    gui.test_run = options;
    gui.remember_files = !options; // a test run leaves the recent list alone

    // Kept for the life of the process; Windows closes it at exit.
    CreateMutexW(nullptr, FALSE, INSTANCE_MUTEX);
    if (GetLastError() != ERROR_ALREADY_EXISTS)
    {
        gui.primary = true;
        return false;
    }
    if (options)
    {
        return false;
    }

    HWND primary = nullptr;
    for (int i = 0; i < FIND_PRIMARY_TRIES && primary == nullptr; i++)
    {
        EnumWindows(find_primary_window, (LPARAM)&primary);
        if (primary == nullptr)
        {
            Sleep(FIND_PRIMARY_WAIT_MS);
        }
    }
    if (primary == nullptr)
    {
        return false; // gone or stuck: run on our own
    }

    // We were just launched by the person, so we may give the running Hanko the foreground.
    DWORD process = 0;
    GetWindowThreadProcessId(primary, &process);
    AllowSetForegroundWindow(process);
    COPYDATASTRUCT data = {};
    data.dwData = OPEN_FILES_MESSAGE;
    data.cbData = (DWORD)(files.size() * sizeof(wchar_t));
    data.lpData = files.empty() ? nullptr : files.data();
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(primary, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG,
                               FORWARD_TIMEOUT_MS, &result) != 0;
}

// The first lines of the log: what runs, where, and with what, for reading problem reports.
static void log_start()
{
    std::string command_line;
    utf8_from_wide(GetCommandLineW(), command_line);
    log_info(APP_NAME_TEXT " " VERSION_TEXT " starting%s", gui.test_run ? " (test run)" : "");
    log_info("command line: %s", command_line.c_str());
    log_info("settings and stamps in %s", file_app_data_folder().c_str());
}

// An unhandled crash: one last line in the log (the code and where), then Windows' own
// handling (the program ends).
static LONG WINAPI log_crash(EXCEPTION_POINTERS* exception)
{
    const EXCEPTION_RECORD* record = exception != nullptr ? exception->ExceptionRecord : nullptr;
    HMODULE module = GetModuleHandleW(nullptr);
    uintptr_t address = record != nullptr ? (uintptr_t)record->ExceptionAddress : 0;
    log_error("crash: exception 0x%08lX at exe+0x%llX",
              record != nullptr ? record->ExceptionCode : 0,
              (unsigned long long)(address - (uintptr_t)module));
    return EXCEPTION_CONTINUE_SEARCH;
}

// EnumWindows: the window with our class and the primary mark, into *(HWND*)found.
static BOOL CALLBACK find_primary_window(HWND hwnd, LPARAM found)
{
    wchar_t name[64];
    if (GetClassNameW(hwnd, name, 64) > 0 && wcscmp(name, WINDOW_CLASS) == 0 &&
        GetPropW(hwnd, PRIMARY_PROPERTY) != nullptr)
    {
        *(HWND*)found = hwnd;
        return FALSE;
    }
    return TRUE;
}

// Files from another launch: opened as tabs before the next frame, and the window comes to
// the front (restored if minimized). False if the message isn't ours.
static bool receive_files(const COPYDATASTRUCT* data)
{
    if (data == nullptr || data->dwData != OPEN_FILES_MESSAGE)
    {
        return false;
    }
    const wchar_t* text = (const wchar_t*)data->lpData;
    size_t count = data->cbData / sizeof(wchar_t);
    size_t start = 0;
    for (size_t i = 0; text != nullptr && i < count; i++)
    {
        if (text[i] != L'\0')
        {
            continue;
        }
        std::string path;
        if (i > start && utf8_from_wide(text + start, path))
        {
            gui.pending_files.push_back(path);
        }
        start = i + 1;
    }
    log_info("%zu file(s) from another launch", gui.pending_files.size());
    if (IsIconic(gui.hwnd))
    {
        ShowWindow(gui.hwnd, SW_RESTORE);
    }
    SetForegroundWindow(gui.hwnd);
    gui.idle_frames = 0;
    return true;
}

// True if the option at i is followed by values arguments that aren't options themselves
// ("--zoom --screenshot x" must not take "--screenshot" as the zoom). Negative numbers are
// values: options start with two dashes.
static bool values_follow(LPWSTR* arguments, int count, int i, int values)
{
    if (i + values >= count)
    {
        return false;
    }
    for (int j = 1; j <= values; j++)
    {
        const wchar_t* value = arguments[i + j];
        if (value[0] == L'-' && value[1] == L'-')
        {
            return false;
        }
    }
    return true;
}

// --test-signature: the signature pad open, with a stroke on it as if drawn with the mouse.
static void test_signature()
{
    tools_new_signature(gui.tools);
    std::vector<Point> wave;
    for (int i = 0; i < TEST_SIGNATURE_POINTS; i++)
    {
        double t = (double)i / (TEST_SIGNATURE_POINTS - 1);
        double angle = t * TEST_SIGNATURE_WAVES * TWO_PI;
        wave.push_back({ TEST_SIGNATURE_LEFT + t * TEST_SIGNATURE_WIDTH,
                         TEST_SIGNATURE_MIDDLE - TEST_SIGNATURE_AMPLITUDE * std::sin(angle) });
    }
    gui.tools.signature_strokes.push_back(wave);
    gui.tools.signature_strokes.push_back({ TEST_SIGNATURE_DOT });
}

// One step of --test-soak, before each frame: a zoom every few frames (cycling 10% to 800%),
// a scroll, a stamp placed and later deleted, and the file closed and opened again now and
// then. Quits (discarding changes) when the time is up.
static void soak_step()
{
    if (gui.soak_end == 0)
    {
        return;
    }
    if (GetTickCount64() >= gui.soak_end)
    {
        gui.soak_end = 0;
        log_info("soak: done after %d frames", gui.soak_frame);
        gui.quit_confirmed = true;
        PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    DocumentTab* tab = active_tab();
    if (tab == nullptr || !tab->viewer.open)
    {
        return;
    }
    int frame = gui.soak_frame++;
    const double zooms[] = { 0.1, 0.5, 1.0, 2.0, 4.0, 8.0, 1.5, 0.25 };
    if (frame % SOAK_ZOOM_FRAMES == 0)
    {
        tab->viewer.zoom_request = ZoomRequest::EXACT;
        tab->viewer.zoom_target =
            zooms[(size_t)(frame / SOAK_ZOOM_FRAMES) % (sizeof(zooms) / sizeof(zooms[0]))];
    }
    else
    {
        tab->viewer.scroll_request = true;
        tab->viewer.requested_scroll_x = (float)((frame * 37) % 2000);
        tab->viewer.requested_scroll_y = (float)((frame * 53) % 3000);
    }
    if (frame % SOAK_STAMP_FRAMES == 0)
    {
        int stamps = std::max((int)gui.tools.stamps.size(), 1);
        editor_place_stamp(*tab, gui.tools, frame / SOAK_STAMP_FRAMES % stamps, 0,
                           (double)(50 + frame % 400), (double)(50 + frame % 300));
    }
    // Delete what the soak placed: only when everything selected is new.
    bool only_new = true;
    for (const EditorMarkup& markup : tab->markups)
    {
        only_new = only_new && (!markup.selected || markup.is_new);
    }
    if (frame % SOAK_STAMP_FRAMES == SOAK_STAMP_FRAMES / 2 && only_new)
    {
        editor_delete_selected(*tab);
    }
    if (frame % SOAK_REOPEN_FRAMES == SOAK_REOPEN_FRAMES - 1)
    {
        std::string path = tab->viewer.path;
        close_tab(gui.active);
        open_file(path);
    }
}

// Copies the back buffer (before Present, while it still holds this frame) through a CPU
// readable texture into a BMP file.
static void save_screenshot()
{
    ID3D11Texture2D* back_buffer = nullptr;
    if (FAILED(gui.swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))))
    {
        log_error("screenshot: can't get the back buffer");
        return;
    }

    D3D11_TEXTURE2D_DESC description;
    back_buffer->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    description.MiscFlags = 0;

    ID3D11Texture2D* staging = nullptr;
    if (FAILED(gui.device->CreateTexture2D(&description, nullptr, &staging)))
    {
        back_buffer->Release();
        log_error("screenshot: can't create a staging texture");
        return;
    }
    gui.context->CopyResource(staging, back_buffer);
    back_buffer->Release();

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(gui.context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
    {
        staging->Release();
        log_error("screenshot: can't read the staging texture");
        return;
    }

    Bitmap bitmap;
    bitmap_create(bitmap, (int)description.Width, (int)description.Height, 0, 0, 0);
    size_t row_bytes = (size_t)description.Width * 4;
    for (UINT y = 0; y < description.Height; y++)
    {
        const uint8_t* source = (const uint8_t*)mapped.pData + (size_t)y * mapped.RowPitch;
        memcpy(&bitmap.pixels[(size_t)y * row_bytes], source, row_bytes);
    }
    gui.context->Unmap(staging, 0);
    staging->Release();

    if (bitmap_write_bmp(bitmap, gui.screenshot_path))
    {
        log_info("screenshot saved to %s", gui.screenshot_path.c_str());
    }
}

// The seal from app.rc in the sizes Windows wants at this DPI: large for Alt+Tab and the
// taskbar, small for the title bar. Replaces (and frees) the ones set before.
static void set_window_icons(UINT dpi)
{
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HICON big_icon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(RESOURCE_APP_ICON), IMAGE_ICON,
                                       GetSystemMetricsForDpi(SM_CXICON, dpi),
                                       GetSystemMetricsForDpi(SM_CYICON, dpi), LR_DEFAULTCOLOR);
    HICON small_icon =
        (HICON)LoadImageW(instance, MAKEINTRESOURCEW(RESOURCE_APP_ICON), IMAGE_ICON,
                          GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                          GetSystemMetricsForDpi(SM_CYSMICON, dpi), LR_DEFAULTCOLOR);
    if (big_icon != nullptr)
    {
        SendMessageW(gui.hwnd, WM_SETICON, ICON_BIG, (LPARAM)big_icon);
        if (gui.icon_big != nullptr)
        {
            DestroyIcon(gui.icon_big);
        }
        gui.icon_big = big_icon;
    }
    if (small_icon != nullptr)
    {
        SendMessageW(gui.hwnd, WM_SETICON, ICON_SMALL, (LPARAM)small_icon);
        if (gui.icon_small != nullptr)
        {
            DestroyIcon(gui.icon_small);
        }
        gui.icon_small = small_icon;
    }
}
