#include "gui/viewer.hpp"
#include "log.hpp"
#include "render/bitmap.hpp"
#include "utf8.hpp"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <windows.h>

#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

constexpr int WINDOW_WIDTH = 1280;
constexpr int WINDOW_HEIGHT = 900;
constexpr float UI_FONT_SIZE = 17.0f;
constexpr const wchar_t* WINDOW_CLASS = L"pdf-gui";
constexpr const wchar_t* APP_NAME = L"pdf";
constexpr UINT SWAP_CHAIN_BUFFERS = 2;
constexpr DWORD OCCLUDED_SLEEP_MS = 10;
constexpr const char* LOG_FILE_NAME = "pdf-gui.log";
constexpr int SCREENSHOT_FRAMES = 5; // frames drawn before a --screenshot is taken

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
    std::string dropped_file;
    std::string error_message;
    bool show_error = false;
    bool quit = false;
    Viewer viewer;
    float new_dpi_scale = 0.0f;  // set by WM_DPICHANGED, applied before the next frame
    std::string screenshot_path; // --screenshot: save the window after a few frames, then quit
    int frames_drawn = 0;
};

static Gui gui;

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
static bool create_device();
static void destroy_device();
static void create_render_target();
static void destroy_render_target();
static void setup_imgui(float dpi_scale);
static void apply_style(float dpi_scale);
static void run_frame();
static void draw_menu();
static void draw_status_bar(float height);
static void handle_shortcuts();
static void open_file(const std::string& path);
static void open_file_dialog();
static void update_title();
static std::string executable_folder();
static void read_command_line();
static void save_screenshot();

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    log_open_file(executable_folder() + LOG_FILE_NAME);
    ImGui_ImplWin32_EnableDpiAwareness();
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

    DragAcceptFiles(gui.hwnd, TRUE);
    ShowWindow(gui.hwnd, show);
    UpdateWindow(gui.hwnd);

    // The monitor the window actually opened on decides the scale.
    dpi_scale = (float)GetDpiForWindow(gui.hwnd) / (float)USER_DEFAULT_SCREEN_DPI;
    setup_imgui(dpi_scale);
    gui.viewer.dpi_scale = dpi_scale;
    read_command_line();

    // Main loop: messages, then one frame. Everything runs on this thread.
    while (!gui.quit)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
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
            viewer_set_dpi_scale(gui.viewer, gui.new_dpi_scale);
            gui.new_dpi_scale = 0.0f;
        }

        run_frame();
    }

    viewer_close(gui.viewer);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroy_device();
    DestroyWindow(gui.hwnd);
    UnregisterClassW(WINDOW_CLASS, instance);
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

        case WM_DROPFILES:
        {
            HDROP drop = (HDROP)wparam;
            UINT len = DragQueryFileW(drop, 0, nullptr, 0);
            std::vector<wchar_t> name((size_t)len + 1);
            if (len > 0 && DragQueryFileW(drop, 0, name.data(), len + 1) > 0)
            {
                utf8_from_wide(name.data(), gui.dropped_file);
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
            return 0;
        }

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

    // Segoe UI is on every Windows; fall back to ImGui's built-in font.
    wchar_t windows_folder[MAX_PATH];
    std::string folder;
    UINT len = GetWindowsDirectoryW(windows_folder, MAX_PATH);
    if (len > 0 && len < MAX_PATH && utf8_from_wide(windows_folder, folder))
    {
        std::string font_path = folder + "\\Fonts\\segoeui.ttf";
        std::vector<wchar_t> wide_font_path;
        if (utf8_to_wide(font_path, wide_font_path) &&
            GetFileAttributesW(wide_font_path.data()) != INVALID_FILE_ATTRIBUTES)
        {
            io.Fonts->AddFontFromFileTTF(font_path.c_str(), UI_FONT_SIZE);
        }
    }

    ImGui_ImplWin32_Init(gui.hwnd);
    ImGui_ImplDX11_Init(gui.device, gui.context);
}

// Sizes are scaled once into the style, so a new scale starts from a fresh style.
static void apply_style(float dpi_scale)
{
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsDark();
    style.WindowRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.ScaleAllSizes(dpi_scale);
    style.FontScaleDpi = dpi_scale;
}

static void run_frame()
{
    if (!gui.dropped_file.empty())
    {
        std::string path = gui.dropped_file;
        gui.dropped_file.clear();
        open_file(path);
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    handle_shortcuts();

    // One full-window ImGui window: menu bar, page view, status bar.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar |
                             ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("main", nullptr, flags);
    ImGui::PopStyleVar();

    draw_menu();
    float status_height = ImGui::GetFrameHeight();
    ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("view", ImVec2(available.x, available.y - status_height));
    viewer_draw(gui.viewer, gui.device);
    ImGui::EndChild();
    draw_status_bar(status_height);

    if (gui.show_error)
    {
        ImGui::OpenPopup("Can't open the file");
        gui.show_error = false;
    }
    if (ImGui::BeginPopupModal("Can't open the file", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted(gui.error_message.c_str());
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
    ImGui::Render();

    const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    gui.context->OMSetRenderTargets(1, &gui.render_target, nullptr);
    gui.context->ClearRenderTargetView(gui.render_target, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    gui.frames_drawn++;
    if (!gui.screenshot_path.empty() && gui.frames_drawn == SCREENSHOT_FRAMES)
    {
        save_screenshot();
        PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
    }

    HRESULT result = gui.swap_chain->Present(1, 0); // vsync
    gui.occluded = result == DXGI_STATUS_OCCLUDED;
}

static void draw_menu()
{
    if (!ImGui::BeginMenuBar())
    {
        return;
    }

    Viewer& viewer = gui.viewer;
    if (ImGui::BeginMenu("File"))
    {
        if (ImGui::MenuItem("Open...", "Ctrl+O"))
        {
            open_file_dialog();
        }
        if (ImGui::MenuItem("Close", "Ctrl+W", false, viewer.open))
        {
            viewer_close(viewer);
            update_title();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit", "Alt+F4"))
        {
            PostMessageW(gui.hwnd, WM_CLOSE, 0, 0);
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View", viewer.open))
    {
        if (ImGui::MenuItem("Zoom In", "Ctrl+="))
        {
            viewer.zoom_request = ZoomRequest::STEP_IN;
        }
        if (ImGui::MenuItem("Zoom Out", "Ctrl+-"))
        {
            viewer.zoom_request = ZoomRequest::STEP_OUT;
        }
        if (ImGui::MenuItem("Actual Size", "Ctrl+0"))
        {
            viewer.zoom_request = ZoomRequest::ACTUAL_SIZE;
        }
        if (ImGui::MenuItem("Fit Width", "Ctrl+1"))
        {
            viewer.zoom_request = ZoomRequest::FIT_WIDTH;
        }
        if (ImGui::MenuItem("Fit Page", "Ctrl+2"))
        {
            viewer.zoom_request = ZoomRequest::FIT_PAGE;
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Go", viewer.open))
    {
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

    ImGui::EndMenuBar();
}

static void draw_status_bar(float height)
{
    const Viewer& viewer = gui.viewer;
    ImGui::BeginChild("status", ImVec2(0.0f, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPosX(ImGui::GetStyle().ItemSpacing.x);
    if (viewer.open)
    {
        ImGui::Text("Page %d of %d", viewer.current_page + 1, (int)viewer.document.pages.size());
        ImGui::SameLine(0.0f, 24.0f);
        ImGui::Text("%d%%", viewer_zoom_percent(viewer));
        ImGui::SameLine(0.0f, 24.0f);
        ImGui::TextUnformatted(viewer.path.c_str());
    }
    else
    {
        ImGui::TextUnformatted("No document");
    }
    ImGui::EndChild();
}

static void handle_shortcuts()
{
    Viewer& viewer = gui.viewer;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O))
    {
        open_file_dialog();
    }
    if (!viewer.open || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
    {
        return;
    }

    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_W))
    {
        viewer_close(viewer);
        update_title();
        return;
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
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_0))
    {
        viewer.zoom_request = ZoomRequest::ACTUAL_SIZE;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_1))
    {
        viewer.zoom_request = ZoomRequest::FIT_WIDTH;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_2))
    {
        viewer.zoom_request = ZoomRequest::FIT_PAGE;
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

static void open_file(const std::string& path)
{
    log_clear_last_error();
    if (!viewer_open(gui.viewer, path))
    {
        gui.error_message = path + "\n\n" + log_last_error();
        gui.show_error = true;
        return;
    }
    update_title();
}

// The standard Windows open dialog, PDFs only.
static void open_file_dialog()
{
    wchar_t file_name[MAX_PATH] = {};
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gui.hwnd;
    dialog.lpstrFilter = L"PDF files (*.pdf)\0*.pdf\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = file_name;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog))
    {
        return; // cancelled
    }

    std::string path;
    if (utf8_from_wide(file_name, path))
    {
        open_file(path);
    }
}

static void update_title()
{
    std::string title = "pdf";
    if (gui.viewer.open)
    {
        size_t slash = gui.viewer.path.find_last_of("\\/");
        title = gui.viewer.path.substr(slash == std::string::npos ? 0 : slash + 1) + " - pdf";
    }

    std::vector<wchar_t> wide;
    if (utf8_to_wide(title, wide))
    {
        SetWindowTextW(gui.hwnd, wide.data());
    }
}

static std::string executable_folder()
{
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::string folder;
    if (len == 0 || len >= MAX_PATH || !utf8_from_wide(path, folder))
    {
        return "";
    }
    size_t slash = folder.find_last_of("\\/");
    return slash == std::string::npos ? "" : folder.substr(0, slash + 1);
}

// pdf-gui.exe [file.pdf] [--zoom percent] [--page number] [--screenshot out.bmp]
static void read_command_line()
{
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr)
    {
        return;
    }

    std::string file;
    int zoom_percent = 0;
    int page_number = 0;
    for (int i = 1; i < count; i++)
    {
        std::string argument;
        if (!utf8_from_wide(arguments[i], argument))
        {
            continue;
        }
        if (argument == "--page" && i + 1 < count)
        {
            std::string number;
            utf8_from_wide(arguments[i + 1], number);
            page_number = atoi(number.c_str());
            i++;
            continue;
        }
        if (argument == "--zoom" && i + 1 < count)
        {
            std::string percent;
            utf8_from_wide(arguments[i + 1], percent);
            zoom_percent = atoi(percent.c_str());
            i++;
            continue;
        }
        if (argument == "--screenshot" && i + 1 < count)
        {
            utf8_from_wide(arguments[i + 1], gui.screenshot_path);
            i++;
            continue;
        }
        file = argument;
    }
    LocalFree(arguments);

    if (!file.empty())
    {
        open_file(file);
    }
    if (zoom_percent > 0 && gui.viewer.open)
    {
        gui.viewer.zoom_request = ZoomRequest::EXACT;
        gui.viewer.zoom_target = zoom_percent / 100.0;
    }
    if (page_number > 0 && gui.viewer.open)
    {
        gui.viewer.page_request = page_number - 1;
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
