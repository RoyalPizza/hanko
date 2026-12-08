#pragma once

#include "gui/texture.hpp"
#include "pdf/pdf_document.hpp"
#include "render/pdf_render.hpp"

#include <d3d11.h>

#include <string>
#include <vector>

// The page view: pages stacked top to bottom, scroll, pan and zoom. Pages are rendered to
// textures at the current zoom; a page that fits in one texture is rendered whole (panning is
// free), a bigger one only around the visible part.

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

struct Viewer
{
    bool open = false;
    std::string path;
    PdfDocument document;
    RenderCache cache;
    std::vector<PageTexture> pages;
    double zoom = 1.0;
    double dpi_scale = 1.0; // monitor scale: 100% zoom shows the page at its real size

    // Requests from menus and keys, carried out on the next draw, where the view size is known.
    ZoomRequest zoom_request = ZoomRequest::NONE;
    double zoom_target = 1.0;
    int page_request = -1;
    bool scroll_to_top = false;

    int current_page = 0;

    // The page view as it was last frame, for zoom anchoring and panning.
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float view_width = 0.0f;
    float view_height = 0.0f;
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    bool hovered = false;
    bool panning = false;
    float wheel_total = 0.0f; // Ctrl+wheel movement not yet turned into zoom steps
};

// Opens a PDF, replacing what is open. Logs and returns false if it can't be opened; the old
// document stays open then.
bool viewer_open(Viewer& viewer, const std::string& path);

// Closes the document and frees its textures.
void viewer_close(Viewer& viewer);

// Draws the page view filling the rest of the current ImGui window, handling mouse and
// requests. Renders and uploads page textures as needed.
void viewer_draw(Viewer& viewer, ID3D11Device* device);

// Sets the monitor scale (1 = 96 dpi). Pages are rendered again at the new size.
void viewer_set_dpi_scale(Viewer& viewer, double dpi_scale);

// Zoom as a percentage, for display.
int viewer_zoom_percent(const Viewer& viewer);
