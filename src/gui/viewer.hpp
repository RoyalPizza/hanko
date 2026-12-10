#pragma once

#include "gui/texture.hpp"
#include "pdf/pdf_document.hpp"
#include "render/pdf_render.hpp"

#include "imgui.h"

#include <d3d11.h>

#include <string>
#include <vector>

// The page view: pages stacked top to bottom, scroll, pan and zoom. Pages are rendered to
// textures at the current zoom, without their annotations (the editor draws those on top). A
// page that fits in one texture is rendered whole (panning is free), a bigger one only around
// the visible part.
//
// Each frame: viewer_begin, then anything drawn on top of the pages (using the helpers below),
// then viewer_end.

enum class ZoomRequest
{
    NONE,
    STEP_IN,
    STEP_OUT,
    ACTUAL_SIZE,
    FIT_WIDTH,
    FIT_PAGE,
    EXACT, // zoom to Viewer::zoom_target
};

// A page's texture and what it shows.
struct PageTexture
{
    Texture texture;
    double zoom = 0.0;
    IntRect area;        // in page pixels at that zoom
    bool failed = false; // rendering or upload failed for this zoom and area: don't retry
};

// Where every page sits in the scrollable area, at the current zoom, in pixels.
struct ViewerLayout
{
    std::vector<float> x;
    std::vector<float> y;
    std::vector<int> width;
    std::vector<int> height;
    float content_width = 0.0f;
    float content_height = 0.0f;
    // Room to pan past the pages' edges: above and below always, left and right once the
    // pages are wider than the view.
    float slack_x = 0.0f;
    float slack_y = 0.0f;
};

struct Viewer
{
    bool open = false;
    std::string path;
    PdfDocument document;
    RenderCache cache;
    std::vector<PageTexture> pages;
    ViewerLayout layout;
    double zoom = 1.0;
    double dpi_scale = 1.0; // monitor scale: 100% zoom shows the page at its real size

    // Requests from menus and keys, carried out on the next draw, where the view size is known.
    ZoomRequest zoom_request = ZoomRequest::NONE;
    double zoom_target = 1.0;
    int page_request = -1;
    bool scroll_to_top = false;
    bool scroll_request = false; // scroll to (requested_scroll_x, requested_scroll_y)
    float requested_scroll_x = 0.0f;
    float requested_scroll_y = 0.0f;

    int current_page = 0;
    bool busy = false; // pages are still waiting to be rendered: keep drawing frames

    // The page view as it is this frame (set by viewer_begin).
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float view_width = 0.0f;
    float view_height = 0.0f;
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    bool hovered = false;
    bool panning = false;
    bool left_button_pans = false; // set by the caller: the Hand tool is on
    ImGuiMouseButton pan_button = ImGuiMouseButton_Middle;
    float wheel_total = 0.0f; // wheel movement not yet turned into zoom steps
};

// Opens a PDF, replacing what is open. Logs and returns false if it can't be opened; the old
// document stays open then.
bool viewer_open(Viewer& viewer, const std::string& path);

// A page was inserted into the document at index (pdf_pages_insert_blank): makes room for its
// texture.
void viewer_page_inserted(Viewer& viewer, size_t index);

// The document's pages changed (pages added or taken away in memory): drops every page's
// texture and makes room for the pages as they are now.
void viewer_pages_changed(Viewer& viewer);

// Closes the document and frees its textures.
void viewer_close(Viewer& viewer);

// Starts the page view, filling the rest of the current ImGui window: handles zoom, pan and
// requests, and draws the pages. Returns false if no document is open (the view is finished
// then; don't call viewer_end).
bool viewer_begin(Viewer& viewer, ID3D11Device* device);

// Finishes the page view.
void viewer_end(Viewer& viewer);

// Screen pixels per display point (a point on the page as shown) at the current zoom.
double viewer_pixels_per_point(const Viewer& viewer);

// The current render resolution (dots per inch) for page textures.
double viewer_render_dpi(const Viewer& viewer);

// Screen position of a page's top-left corner, this frame.
void viewer_page_corner(const Viewer& viewer, size_t page, float& x, float& y);

// True if the page is at least partly in view.
bool viewer_page_visible(const Viewer& viewer, size_t page);

// The page and display point under a screen position. Returns false if it isn't on a page.
bool viewer_point_on_page(const Viewer& viewer, float screen_x, float screen_y, size_t& page,
                          double& display_x, double& display_y);

// True if the mouse is over the pages area (not its scrollbars) and nothing else has it.
bool viewer_mouse_in_pages(const Viewer& viewer);

// Sets the monitor scale (1 = 96 dpi). Pages are rendered again at the new size.
void viewer_set_dpi_scale(Viewer& viewer, double dpi_scale);

// Zoom as a percentage, for display.
int viewer_zoom_percent(const Viewer& viewer);
