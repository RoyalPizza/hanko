#include "gui/viewer.hpp"

#include "gui/icons.hpp"
#include "gui/theme.hpp"

#include "imgui.h"

#include <cfloat>
#include <cmath>
#include <cstdint>

constexpr double BASE_DPI = 96.0; // 100% zoom: one CSS-style pixel per 1/96 inch
constexpr double POINTS_PER_INCH = 72.0;
constexpr float PAGE_GAP = 16.0f;
constexpr float PAGE_MARGIN = 24.0f;
constexpr float PAN_SLACK = 150.0f; // pixels the pages can be panned past their edges, at 100%
constexpr float SHADOW_OFFSET = 3.0f;
constexpr int MAX_TEXTURE_SIDE = 4096;
constexpr double MIN_ZOOM = 0.1;
constexpr double MAX_ZOOM = 16.0;
constexpr double ZOOM_STEPS[] = { 0.1,  0.25, 0.33, 0.5, 0.67, 0.75, 0.9, 1.0, 1.1,  1.25, 1.5,
                                  1.75, 2.0,  2.5,  3.0, 4.0,  5.0,  6.0, 8.0, 12.0, 16.0 };
constexpr double ZOOM_STEP_EPSILON = 0.001;
constexpr ImU32 PAGE_COLOR = IM_COL32(255, 255, 255, 255);
// The pan cursor, drawn by us (Windows has no grab cursor; its "hand" is the pointing finger
// for links): an icon this many times the font size, outlined this many pixels.
constexpr float PAN_CURSOR_SCALE = 1.3f;
constexpr float PAN_CURSOR_OUTLINE = 1.0f;
constexpr ImU32 PAN_CURSOR_FILL = IM_COL32(255, 255, 255, 255);
constexpr ImU32 PAN_CURSOR_EDGE = IM_COL32(0, 0, 0, 255);
constexpr int RENDERS_PER_FRAME = 1; // more pages wait a frame, showing their old texture scaled

static void compute_layout(Viewer& viewer, double zoom, float view_width, ViewerLayout& layout);
static double zoom_step(double zoom, int direction);
static double clamp_zoom(double zoom);
static int page_at(const ViewerLayout& layout, float content_y);
static void apply_zoom(Viewer& viewer, double new_zoom, ImVec2 anchor, float view_width,
                       ViewerLayout& layout, ImVec2& scroll);
static bool update_texture(Viewer& viewer, ID3D11Device* device, size_t index,
                           const IntRect& visible, int& renders_left);
static void grow_around(int visible_start, int visible_end, int limit, int margin, int& start,
                        int& end);
static bool rect_contains(const IntRect& outer, const IntRect& inner);
static void draw_background_pattern();
static void draw_pan_cursor(bool grabbing);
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

void viewer_page_inserted(Viewer& viewer, size_t index)
{
    if (index > viewer.pages.size())
    {
        index = viewer.pages.size();
    }
    viewer.pages.insert(viewer.pages.begin() + (ptrdiff_t)index, PageTexture{});
}

void viewer_pages_changed(Viewer& viewer)
{
    for (PageTexture& page : viewer.pages)
    {
        texture_destroy(page.texture);
    }
    viewer.pages.assign(viewer.document.pages.size(), PageTexture{});
}

void viewer_close(Viewer& viewer)
{
    for (PageTexture& page : viewer.pages)
    {
        texture_destroy(page.texture);
    }
    viewer.pages.clear();
    viewer.layout = ViewerLayout{};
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

double viewer_render_dpi(const Viewer& viewer)
{
    return BASE_DPI * viewer.dpi_scale * viewer.zoom;
}

double viewer_pixels_per_point(const Viewer& viewer)
{
    return viewer_render_dpi(viewer) / POINTS_PER_INCH;
}

void viewer_page_corner(const Viewer& viewer, size_t page, float& x, float& y)
{
    x = viewer.origin_x + viewer.layout.x[page] - viewer.scroll_x;
    y = viewer.origin_y + viewer.layout.y[page] - viewer.scroll_y;
}

bool viewer_page_visible(const Viewer& viewer, size_t page)
{
    const ViewerLayout& layout = viewer.layout;
    if (page >= layout.y.size())
    {
        return false;
    }
    float x0 = layout.x[page];
    float y0 = layout.y[page];
    float x1 = x0 + (float)layout.width[page];
    float y1 = y0 + (float)layout.height[page];
    return x1 > viewer.scroll_x && x0 < viewer.scroll_x + viewer.view_width &&
           y1 > viewer.scroll_y && y0 < viewer.scroll_y + viewer.view_height;
}

bool viewer_point_on_page(const Viewer& viewer, float screen_x, float screen_y, size_t& page,
                          double& display_x, double& display_y)
{
    double scale = viewer_pixels_per_point(viewer);
    for (size_t i = 0; i < viewer.layout.y.size(); i++)
    {
        float x0 = 0.0f;
        float y0 = 0.0f;
        viewer_page_corner(viewer, i, x0, y0);
        float x = screen_x - x0;
        float y = screen_y - y0;
        if (x >= 0.0f && y >= 0.0f && x < (float)viewer.layout.width[i] &&
            y < (float)viewer.layout.height[i])
        {
            page = i;
            display_x = x / scale;
            display_y = y / scale;
            return true;
        }
    }
    return false;
}

bool viewer_mouse_in_pages(const Viewer& viewer)
{
    ImVec2 mouse = ImGui::GetIO().MousePos;
    float scrollbar = ImGui::GetStyle().ScrollbarSize;
    return viewer.hovered && mouse.x < viewer.origin_x + viewer.view_width - scrollbar &&
           mouse.y < viewer.origin_y + viewer.view_height - scrollbar;
}

bool viewer_begin(Viewer& viewer, ID3D11Device* device)
{
    ImVec2 available = ImGui::GetContentRegionAvail();
    if (!viewer.open)
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_colors().viewer_background);
        ImGui::BeginChild("empty", available);
        draw_background_pattern();
        draw_hint("Open a PDF with File > Open (Ctrl+O), or drop one on this window.");
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return false;
    }

    ImGuiIO& io = ImGui::GetIO();
    float scrollbar = ImGui::GetStyle().ScrollbarSize;
    float view_width = available.x - scrollbar;
    float view_height = available.y - scrollbar;

    ViewerLayout& layout = viewer.layout;
    compute_layout(viewer, viewer.zoom, view_width, layout);

    // The wheel zooms, keeping the point under the mouse in place (whole steps; touchpads send
    // small deltas). Menu and key zooms keep the middle of the view in place.
    bool set_scroll = false;
    ImVec2 scroll = { viewer.scroll_x, viewer.scroll_y };
    ImVec2 middle = { view_width / 2.0f, view_height / 2.0f };
    if (viewer.hovered)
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

    // A new document starts at the top; a page or position request (maybe the same frame) wins.
    if (viewer.scroll_to_top)
    {
        scroll = { layout.slack_x, layout.slack_y }; // the first page's top, not the slack
        set_scroll = true;
        viewer.scroll_to_top = false;
    }
    if (viewer.scroll_request)
    {
        scroll = { viewer.requested_scroll_x, viewer.requested_scroll_y };
        set_scroll = true;
        viewer.scroll_request = false;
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

    ImGuiWindowFlags flags = ImGuiWindowFlags_HorizontalScrollbar |
                             ImGuiWindowFlags_AlwaysVerticalScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse; // the wheel zooms
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_colors().viewer_background);
    ImGui::BeginChild("pages", available, ImGuiChildFlags_None, flags);
    draw_background_pattern();

    ImVec2 origin = ImGui::GetWindowPos();
    ImVec2 window_size = ImGui::GetWindowSize();
    viewer.origin_x = origin.x;
    viewer.origin_y = origin.y;
    viewer.scroll_x = ImGui::GetScrollX();
    viewer.scroll_y = ImGui::GetScrollY();
    viewer.view_width = window_size.x;
    viewer.view_height = window_size.y;
    viewer.hovered = ImGui::IsWindowHovered();

    // The middle button pans, and the left one too with the Hand tool.
    bool in_pages = viewer_mouse_in_pages(viewer) && !ImGui::IsAnyItemActive();
    if (in_pages && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
    {
        viewer.panning = true;
        viewer.pan_button = ImGuiMouseButton_Middle;
    }
    else if (in_pages && viewer.left_button_pans && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        viewer.panning = true;
        viewer.pan_button = ImGuiMouseButton_Left;
    }
    if (!ImGui::IsMouseDown(viewer.pan_button))
    {
        viewer.panning = false;
    }
    if (viewer.panning || (viewer.left_button_pans && in_pages))
    {
        draw_pan_cursor(viewer.panning);
    }
    if (viewer.panning && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
    {
        ImGui::SetScrollX(viewer.scroll_x - io.MouseDelta.x);
        ImGui::SetScrollY(viewer.scroll_y - io.MouseDelta.y);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    int renders_left = RENDERS_PER_FRAME;
    viewer.busy = false;
    float visible_x0 = viewer.scroll_x;
    float visible_y0 = viewer.scroll_y;
    float visible_x1 = viewer.scroll_x + window_size.x;
    float visible_y1 = viewer.scroll_y + window_size.y;
    for (size_t i = 0; i < layout.y.size(); i++)
    {
        float x0 = layout.x[i];
        float y0 = layout.y[i];
        float x1 = x0 + (float)layout.width[i];
        float y1 = y0 + (float)layout.height[i];
        if (!viewer_page_visible(viewer, i))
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

        float corner_x = 0.0f;
        float corner_y = 0.0f;
        viewer_page_corner(viewer, i, corner_x, corner_y);
        ImVec2 corner = { corner_x, corner_y };
        ImVec2 far_corner = { corner_x + (float)layout.width[i],
                              corner_y + (float)layout.height[i] };
        draw->AddRectFilled(ImVec2(corner.x + SHADOW_OFFSET, corner.y + SHADOW_OFFSET),
                            ImVec2(far_corner.x + SHADOW_OFFSET, far_corner.y + SHADOW_OFFSET),
                            theme_colors().page_shadow);
        draw->AddRectFilled(corner, far_corner, PAGE_COLOR);

        IntRect visible_area = { (int)std::floor(std::fmax(visible_x0, x0) - x0),
                                 (int)std::floor(std::fmax(visible_y0, y0) - y0),
                                 (int)std::ceil(std::fmin(visible_x1, x1) - x0),
                                 (int)std::ceil(std::fmin(visible_y1, y1) - y0) };
        if (!update_texture(viewer, device, i, visible_area, renders_left))
        {
            viewer.busy = true;
        }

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
    return true;
}

void viewer_end(Viewer& viewer)
{
    viewer.current_page = page_at(viewer.layout, viewer.scroll_y + viewer.view_height / 2.0f);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// Pages stacked vertically, centred, with a margin around and a gap between.
static void compute_layout(Viewer& viewer, double zoom, float view_width, ViewerLayout& layout)
{
    size_t count = viewer.document.pages.size();
    layout = ViewerLayout{};
    double dpi = BASE_DPI * viewer.dpi_scale * zoom;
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

    float slack = PAN_SLACK * (float)viewer.dpi_scale;
    float pages_width = (float)widest + 2.0f * PAGE_MARGIN;
    // Only once the pages overflow (not by rounding at fit width).
    layout.slack_x = pages_width > view_width + 1.0f ? slack : 0.0f;
    layout.slack_y = slack;
    layout.content_width = pages_width + 2.0f * layout.slack_x;
    float area_width = layout.content_width > view_width ? layout.content_width : view_width;
    float left = PAGE_MARGIN + layout.slack_x;
    float y = PAGE_MARGIN + layout.slack_y;
    for (size_t i = 0; i < count; i++)
    {
        float x = (area_width - (float)layout.width[i]) / 2.0f;
        layout.x.push_back(x > left ? x : left);
        layout.y.push_back(y);
        y += (float)layout.height[i] + PAGE_GAP;
    }
    layout.content_height = y - PAGE_GAP + PAGE_MARGIN + layout.slack_y;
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

static int page_at(const ViewerLayout& layout, float content_y)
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
                       ViewerLayout& layout, ImVec2& scroll)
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
// Returns false if the texture is still out of date (waiting for its turn).
static bool update_texture(Viewer& viewer, ID3D11Device* device, size_t index,
                           const IntRect& visible, int& renders_left)
{
    PageTexture& page = viewer.pages[index];
    IntRect whole_page = { 0, 0, viewer.layout.width[index], viewer.layout.height[index] };
    bool fits = whole_page.x1 <= MAX_TEXTURE_SIDE && whole_page.y1 <= MAX_TEXTURE_SIDE;
    IntRect needed = fits ? whole_page : visible;
    bool current = page.zoom == viewer.zoom && rect_contains(page.area, needed);
    if (current && (page.texture.view != nullptr || page.failed))
    {
        return true;
    }
    if (renders_left <= 0)
    {
        return false;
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

    // Annotations are drawn on top by the editor, one texture each, so they stay clickable.
    Bitmap bitmap;
    pdf_render_page(viewer.document, viewer.cache, index, viewer_render_dpi(viewer), wanted, false,
                    bitmap);
    page.zoom = viewer.zoom;
    page.area = wanted;
    page.failed = !texture_create(device, bitmap, page.texture);
    return true;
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

// An open hand, or a closed one while dragging, centred on the mouse in place of the system
// cursor; white with a dark edge so it shows on pages and backgrounds alike.
static void draw_pan_cursor(bool grabbing)
{
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    const char* icon = grabbing ? ICON_GRAB : ICON_HAND;
    float size = ImGui::GetFontSize() * PAN_CURSOR_SCALE;
    ImFont* font = ImGui::GetFont();
    ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, icon);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    ImVec2 at(std::floor(mouse.x - extent.x / 2.0f), std::floor(mouse.y - extent.y / 2.0f));
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    float edge = std::fmax(1.0f, PAN_CURSOR_OUTLINE * ImGui::GetStyle().FontScaleDpi);
    for (int dy = -1; dy <= 1; dy++)
    {
        for (int dx = -1; dx <= 1; dx++)
        {
            if (dx != 0 || dy != 0)
            {
                draw->AddText(font, size, ImVec2(at.x + dx * edge, at.y + dy * edge),
                              PAN_CURSOR_EDGE, icon);
            }
        }
    }
    draw->AddText(font, size, at, PAN_CURSOR_FILL, icon);
}

// The theme's pattern behind the pages, over the visible part of the view; it stays put while
// the pages scroll over it.
static void draw_background_pattern()
{
    ImVec2 min = ImGui::GetWindowPos();
    ImVec2 size = ImGui::GetWindowSize();
    theme_draw_pattern(ImGui::GetWindowDrawList(), min, ImVec2(min.x + size.x, min.y + size.y),
                       ImGui::GetStyle().FontScaleDpi);
}

static void draw_hint(const char* text)
{
    ImVec2 size = ImGui::GetWindowSize();
    ImVec2 text_size = ImGui::CalcTextSize(text);
    ImVec2 position = ImGui::GetWindowPos();
    ImGui::GetWindowDrawList()->AddText(ImVec2(position.x + (size.x - text_size.x) / 2.0f,
                                               position.y + (size.y - text_size.y) / 2.0f),
                                        theme_colors().hint, text);
}
