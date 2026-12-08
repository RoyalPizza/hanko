#include "gui/viewer.hpp"

#include "imgui.h"

#include <cmath>
#include <cstdint>

constexpr double BASE_DPI = 96.0; // 100% zoom: one CSS-style pixel per 1/96 inch
constexpr float PAGE_GAP = 16.0f;
constexpr float PAGE_MARGIN = 24.0f;
constexpr float SHADOW_OFFSET = 3.0f;
constexpr int MAX_TEXTURE_SIDE = 4096;
constexpr double MIN_ZOOM = 0.1;
constexpr double MAX_ZOOM = 16.0;
constexpr double ZOOM_STEPS[] = { 0.1,  0.25, 0.33, 0.5, 0.67, 0.75, 0.9, 1.0, 1.1,  1.25, 1.5,
                                  1.75, 2.0,  2.5,  3.0, 4.0,  5.0,  6.0, 8.0, 12.0, 16.0 };
constexpr double ZOOM_STEP_EPSILON = 0.001;
constexpr ImU32 BACKGROUND_COLOR = IM_COL32(70, 70, 74, 255);
constexpr ImU32 PAGE_COLOR = IM_COL32(255, 255, 255, 255);
constexpr ImU32 SHADOW_COLOR = IM_COL32(0, 0, 0, 90);
constexpr ImU32 HINT_COLOR = IM_COL32(200, 200, 200, 255);
constexpr int RENDERS_PER_FRAME = 1; // more pages wait a frame, showing their old texture scaled

// Where every page sits in the scrollable area, at one zoom.
struct Layout
{
    std::vector<float> x;
    std::vector<float> y;
    std::vector<int> width;
    std::vector<int> height;
    float content_width = 0.0f;
    float content_height = 0.0f;
};

static double render_dpi(const Viewer& viewer, double zoom);
static void compute_layout(Viewer& viewer, double zoom, float view_width, Layout& layout);
static double zoom_step(double zoom, int direction);
static double clamp_zoom(double zoom);
static int page_at(const Layout& layout, float content_y);
static void apply_zoom(Viewer& viewer, double new_zoom, ImVec2 anchor, float view_width,
                       Layout& layout, ImVec2& scroll);
static void update_texture(Viewer& viewer, ID3D11Device* device, size_t index,
                           const Layout& layout, const IntRect& visible, int& renders_left);
static void grow_around(int visible_start, int visible_end, int limit, int margin, int& start,
                        int& end);
static bool rect_contains(const IntRect& outer, const IntRect& inner);
static void draw_hint(const char* text);

bool viewer_open(Viewer& viewer, const std::string& path)
{
    PdfDocument document;
    if (!pdf_document_open(path, document))
    {
        return false;
    }

    viewer_close(viewer);
    viewer.document = std::move(document);
    viewer.cache = RenderCache{};
    viewer.pages.resize(viewer.document.pages.size());
    viewer.path = path;
    viewer.open = true;
    viewer.zoom_request = ZoomRequest::FIT_WIDTH;
    viewer.scroll_to_top = true;
    viewer.current_page = 0;
    return true;
}

void viewer_close(Viewer& viewer)
{
    for (PageTexture& page : viewer.pages)
    {
        texture_destroy(page.texture);
    }
    viewer.pages.clear();
    viewer.document = PdfDocument{};
    viewer.cache = RenderCache{};
    viewer.path.clear();
    viewer.open = false;
    viewer.current_page = 0;
}

void viewer_set_dpi_scale(Viewer& viewer, double dpi_scale)
{
    if (dpi_scale == viewer.dpi_scale)
    {
        return;
    }
    viewer.dpi_scale = dpi_scale;
    for (PageTexture& page : viewer.pages)
    {
        texture_destroy(page.texture);
        page = PageTexture{};
    }
}

int viewer_zoom_percent(const Viewer& viewer)
{
    return (int)std::lround(viewer.zoom * 100.0);
}

void viewer_draw(Viewer& viewer, ID3D11Device* device)
{
    ImVec2 available = ImGui::GetContentRegionAvail();
    if (!viewer.open)
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, BACKGROUND_COLOR);
        ImGui::BeginChild("empty", available);
        draw_hint("Open a PDF with File > Open (Ctrl+O), or drop one on this window.");
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }

    ImGuiIO& io = ImGui::GetIO();
    float scrollbar = ImGui::GetStyle().ScrollbarSize;
    float view_width = available.x - scrollbar;
    float view_height = available.y - scrollbar;

    Layout layout;
    compute_layout(viewer, viewer.zoom, view_width, layout);

    // Zoom: Ctrl+wheel keeps the point under the mouse in place; other zooms keep the middle.
    bool set_scroll = false;
    ImVec2 scroll = { viewer.scroll_x, viewer.scroll_y };
    ImVec2 middle = { view_width / 2.0f, view_height / 2.0f };
    if (viewer.hovered && io.KeyCtrl)
    {
        viewer.wheel_total += io.MouseWheel;
    }
    else
    {
        viewer.wheel_total = 0.0f;
    }
    if (std::fabs(viewer.wheel_total) >= 1.0f)
    {
        int direction = viewer.wheel_total > 0.0f ? 1 : -1;
        viewer.wheel_total -= (float)direction;
        ImVec2 mouse = { io.MousePos.x - viewer.origin_x, io.MousePos.y - viewer.origin_y };
        apply_zoom(viewer, zoom_step(viewer.zoom, direction), mouse, view_width, layout, scroll);
        set_scroll = true;
    }

    switch (viewer.zoom_request)
    {
        case ZoomRequest::NONE:
            break;

        case ZoomRequest::STEP_IN:
            apply_zoom(viewer, zoom_step(viewer.zoom, 1), middle, view_width, layout, scroll);
            set_scroll = true;
            break;

        case ZoomRequest::STEP_OUT:
            apply_zoom(viewer, zoom_step(viewer.zoom, -1), middle, view_width, layout, scroll);
            set_scroll = true;
            break;

        case ZoomRequest::ACTUAL_SIZE:
            apply_zoom(viewer, 1.0, middle, view_width, layout, scroll);
            set_scroll = true;
            break;

        case ZoomRequest::EXACT:
            apply_zoom(viewer, viewer.zoom_target, middle, view_width, layout, scroll);
            set_scroll = true;
            break;

        case ZoomRequest::FIT_WIDTH:
        case ZoomRequest::FIT_PAGE:
        {
            // Sizes at 100%, from the current layout.
            int widest = 1;
            for (size_t i = 0; i < layout.width.size(); i++)
            {
                widest = layout.width[i] > widest ? layout.width[i] : widest;
            }
            double widest_at_100 = widest / viewer.zoom;
            double fit = (view_width - 2.0 * PAGE_MARGIN) / widest_at_100;
            if (viewer.zoom_request == ZoomRequest::FIT_PAGE && !layout.height.empty())
            {
                double page_height_at_100 =
                    layout.height[(size_t)viewer.current_page] / viewer.zoom;
                double fit_height = (view_height - 2.0 * PAGE_MARGIN) / page_height_at_100;
                fit = fit_height < fit ? fit_height : fit;
            }
            apply_zoom(viewer, fit, middle, view_width, layout, scroll);
            set_scroll = true;
            break;
        }
    }
    viewer.zoom_request = ZoomRequest::NONE;

    // A new document starts at the top; a page request (possibly in the same frame) wins.
    if (viewer.scroll_to_top)
    {
        scroll = { 0.0f, 0.0f };
        set_scroll = true;
        viewer.scroll_to_top = false;
    }

    if (viewer.page_request >= 0 && viewer.page_request < (int)layout.y.size())
    {
        scroll.y = layout.y[(size_t)viewer.page_request] - PAGE_MARGIN / 2.0f;
        set_scroll = true;
    }
    viewer.page_request = -1;

    // The content size and scroll apply to this frame's child window, so a zoom never shows a
    // frame with the old scroll position.
    ImGui::SetNextWindowContentSize(ImVec2(layout.content_width, layout.content_height));
    if (set_scroll)
    {
        ImGui::SetNextWindowScroll(scroll);
    }

    ImGuiWindowFlags flags =
        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_AlwaysVerticalScrollbar;
    if (io.KeyCtrl)
    {
        flags |= ImGuiWindowFlags_NoScrollWithMouse; // Ctrl+wheel zooms instead
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, BACKGROUND_COLOR);
    ImGui::BeginChild("pages", available, ImGuiChildFlags_None, flags);

    ImVec2 origin = ImGui::GetWindowPos();
    float scroll_x = ImGui::GetScrollX();
    float scroll_y = ImGui::GetScrollY();
    ImVec2 window_size = ImGui::GetWindowSize();
    viewer.origin_x = origin.x;
    viewer.origin_y = origin.y;
    viewer.scroll_x = scroll_x;
    viewer.scroll_y = scroll_y;
    viewer.view_width = window_size.x;
    viewer.view_height = window_size.y;
    viewer.hovered = ImGui::IsWindowHovered();

    // Drag with the left or middle button to pan.
    bool press = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                 ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    float scrollbar_size = ImGui::GetStyle().ScrollbarSize;
    bool in_pages = io.MousePos.x < origin.x + window_size.x - scrollbar_size &&
                    io.MousePos.y < origin.y + window_size.y - scrollbar_size;
    if (viewer.hovered && press && in_pages && !ImGui::IsAnyItemActive())
    {
        viewer.panning = true;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
    {
        viewer.panning = false;
    }
    if (viewer.panning && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
    {
        ImGui::SetScrollX(scroll_x - io.MouseDelta.x);
        ImGui::SetScrollY(scroll_y - io.MouseDelta.y);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    int renders_left = RENDERS_PER_FRAME;
    float visible_x0 = scroll_x;
    float visible_y0 = scroll_y;
    float visible_x1 = scroll_x + window_size.x;
    float visible_y1 = scroll_y + window_size.y;
    for (size_t i = 0; i < layout.y.size(); i++)
    {
        float x0 = layout.x[i];
        float y0 = layout.y[i];
        float x1 = x0 + (float)layout.width[i];
        float y1 = y0 + (float)layout.height[i];
        bool visible = x1 > visible_x0 && x0 < visible_x1 && y1 > visible_y0 && y0 < visible_y1;
        if (!visible)
        {
            // Free textures of pages well out of view.
            bool out_of_reach =
                y1 < visible_y0 - window_size.y * 2.0f || y0 > visible_y1 + window_size.y * 2.0f;
            if (out_of_reach)
            {
                texture_destroy(viewer.pages[i].texture);
            }
            continue;
        }

        ImVec2 corner = { origin.x + x0 - scroll_x, origin.y + y0 - scroll_y };
        ImVec2 far_corner = { origin.x + x1 - scroll_x, origin.y + y1 - scroll_y };
        draw->AddRectFilled(ImVec2(corner.x + SHADOW_OFFSET, corner.y + SHADOW_OFFSET),
                            ImVec2(far_corner.x + SHADOW_OFFSET, far_corner.y + SHADOW_OFFSET),
                            SHADOW_COLOR);
        draw->AddRectFilled(corner, far_corner, PAGE_COLOR);

        IntRect visible_area = { (int)std::floor(std::fmax(visible_x0, x0) - x0),
                                 (int)std::floor(std::fmax(visible_y0, y0) - y0),
                                 (int)std::ceil(std::fmin(visible_x1, x1) - x0),
                                 (int)std::ceil(std::fmin(visible_y1, y1) - y0) };
        update_texture(viewer, device, i, layout, visible_area, renders_left);

        // A texture from another zoom is drawn scaled until its page's turn to re-render.
        const PageTexture& page = viewer.pages[i];
        if (page.texture.view != nullptr && page.zoom > 0.0)
        {
            float scale = (float)(viewer.zoom / page.zoom);
            ImTextureID id = (ImTextureID)(intptr_t)page.texture.view;
            draw->AddImage(id,
                           ImVec2(corner.x + (float)page.area.x0 * scale,
                                  corner.y + (float)page.area.y0 * scale),
                           ImVec2(corner.x + (float)page.area.x1 * scale,
                                  corner.y + (float)page.area.y1 * scale));
        }
    }

    viewer.current_page = page_at(layout, scroll_y + window_size.y / 2.0f);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static double render_dpi(const Viewer& viewer, double zoom)
{
    return BASE_DPI * viewer.dpi_scale * zoom;
}

// Pages stacked vertically, centred, with a margin around and a gap between.
static void compute_layout(Viewer& viewer, double zoom, float view_width, Layout& layout)
{
    size_t count = viewer.document.pages.size();
    layout = Layout{};
    double dpi = render_dpi(viewer, zoom);
    int widest = 0;
    for (size_t i = 0; i < count; i++)
    {
        int width = 0;
        int height = 0;
        pdf_render_page_size(viewer.document.pages[i], dpi, width, height);
        layout.width.push_back(width);
        layout.height.push_back(height);
        widest = width > widest ? width : widest;
    }

    layout.content_width = (float)widest + 2.0f * PAGE_MARGIN;
    float area_width = layout.content_width > view_width ? layout.content_width : view_width;
    float y = PAGE_MARGIN;
    for (size_t i = 0; i < count; i++)
    {
        float x = (area_width - (float)layout.width[i]) / 2.0f;
        layout.x.push_back(x > PAGE_MARGIN ? x : PAGE_MARGIN);
        layout.y.push_back(y);
        y += (float)layout.height[i] + PAGE_GAP;
    }
    layout.content_height = y - PAGE_GAP + PAGE_MARGIN;
}

// The next zoom step in or out from zoom (which may be between steps after a fit).
static double zoom_step(double zoom, int direction)
{
    size_t count = sizeof(ZOOM_STEPS) / sizeof(ZOOM_STEPS[0]);
    if (direction > 0)
    {
        for (size_t i = 0; i < count; i++)
        {
            if (ZOOM_STEPS[i] > zoom + ZOOM_STEP_EPSILON)
            {
                return ZOOM_STEPS[i];
            }
        }
        return ZOOM_STEPS[count - 1];
    }

    for (size_t i = count; i-- > 0;)
    {
        if (ZOOM_STEPS[i] < zoom - ZOOM_STEP_EPSILON)
        {
            return ZOOM_STEPS[i];
        }
    }
    return ZOOM_STEPS[0];
}

static double clamp_zoom(double zoom)
{
    if (zoom < MIN_ZOOM)
    {
        return MIN_ZOOM;
    }
    return zoom > MAX_ZOOM ? MAX_ZOOM : zoom;
}

static int page_at(const Layout& layout, float content_y)
{
    int best = 0;
    for (size_t i = 0; i < layout.y.size(); i++)
    {
        if (layout.y[i] <= content_y)
        {
            best = (int)i;
        }
    }
    return best;
}

// Changes the zoom so the page point at anchor (view coordinates) stays at anchor.
static void apply_zoom(Viewer& viewer, double new_zoom, ImVec2 anchor, float view_width,
                       Layout& layout, ImVec2& scroll)
{
    new_zoom = clamp_zoom(new_zoom);
    float content_x = scroll.x + anchor.x;
    float content_y = scroll.y + anchor.y;
    size_t page = (size_t)page_at(layout, content_y);
    if (layout.y.empty())
    {
        viewer.zoom = new_zoom;
        return;
    }

    double fraction_x =
        layout.width[page] > 0 ? (content_x - layout.x[page]) / (double)layout.width[page] : 0.0;
    double fraction_y =
        layout.height[page] > 0 ? (content_y - layout.y[page]) / (double)layout.height[page] : 0.0;

    viewer.zoom = new_zoom;
    compute_layout(viewer, new_zoom, view_width, layout);
    float new_x = layout.x[page] + (float)(fraction_x * layout.width[page]);
    float new_y = layout.y[page] + (float)(fraction_y * layout.height[page]);
    scroll.x = new_x - anchor.x > 0.0f ? new_x - anchor.x : 0.0f;
    scroll.y = new_y - anchor.y > 0.0f ? new_y - anchor.y : 0.0f;
}

// Makes sure the page's texture covers its visible part at the current zoom. A page that fits
// in one texture is rendered whole; a bigger one around the visible part, with up to half a view
// extra on each side so small pans don't need a new render. Renders only while renders_left > 0.
static void update_texture(Viewer& viewer, ID3D11Device* device, size_t index,
                           const Layout& layout, const IntRect& visible, int& renders_left)
{
    PageTexture& page = viewer.pages[index];
    IntRect whole_page = { 0, 0, layout.width[index], layout.height[index] };
    bool fits = whole_page.x1 <= MAX_TEXTURE_SIDE && whole_page.y1 <= MAX_TEXTURE_SIDE;
    IntRect needed = fits ? whole_page : visible;
    bool current = page.zoom == viewer.zoom && rect_contains(page.area, needed);
    if (current && (page.texture.view != nullptr || page.failed))
    {
        return;
    }
    if (renders_left <= 0)
    {
        return;
    }
    renders_left--;

    IntRect wanted = whole_page;
    if (!fits)
    {
        grow_around(visible.x0, visible.x1, whole_page.x1, (int)(viewer.view_width / 2.0f),
                    wanted.x0, wanted.x1);
        grow_around(visible.y0, visible.y1, whole_page.y1, (int)(viewer.view_height / 2.0f),
                    wanted.y0, wanted.y1);
    }

    Bitmap bitmap;
    pdf_render_page(viewer.document, viewer.cache, index, render_dpi(viewer, viewer.zoom), wanted,
                    true, bitmap);
    page.zoom = viewer.zoom;
    page.area = wanted;
    page.failed = !texture_create(device, bitmap, page.texture);
}

// The range [start, end) around the visible range, with margin on both sides, at most
// MAX_TEXTURE_SIDE long and within [0, limit). The visible range always stays inside when it
// fits.
static void grow_around(int visible_start, int visible_end, int limit, int margin, int& start,
                        int& end)
{
    int visible_len = visible_end - visible_start;
    int spare = MAX_TEXTURE_SIDE - visible_len;
    if (spare < 0)
    {
        spare = 0;
    }
    if (margin * 2 > spare)
    {
        margin = spare / 2;
    }

    start = visible_start - margin;
    end = visible_end + margin;
    if (start < 0)
    {
        start = 0;
    }
    if (end > limit)
    {
        end = limit;
    }
    if (end - start > MAX_TEXTURE_SIDE)
    {
        end = start + MAX_TEXTURE_SIDE;
    }
}

static bool rect_contains(const IntRect& outer, const IntRect& inner)
{
    return inner.x0 >= outer.x0 && inner.y0 >= outer.y0 && inner.x1 <= outer.x1 &&
           inner.y1 <= outer.y1;
}

static void draw_hint(const char* text)
{
    ImVec2 size = ImGui::GetWindowSize();
    ImVec2 text_size = ImGui::CalcTextSize(text);
    ImVec2 position = ImGui::GetWindowPos();
    ImGui::GetWindowDrawList()->AddText(ImVec2(position.x + (size.x - text_size.x) / 2.0f,
                                               position.y + (size.y - text_size.y) / 2.0f),
                                        HINT_COLOR, text);
}
