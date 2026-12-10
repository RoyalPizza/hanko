#pragma once

#include "font/pdf_font.hpp"
#include "gui/texture.hpp"
#include "render/geometry.hpp"
#include "settings.hpp"
#include "stamp/stamp.hpp"

#include "imgui.h"

#include <d3d11.h>

#include <cstdint>
#include <string>
#include <vector>

// What the editor tabs share: the current tool and its colour and sizes, the settings, the
// stamps (with their preview textures), and the font text markups use. Also the stamps panel,
// the settings dialog and the "Save as stamp" dialog.

enum class Tool
{
    SELECT,
    HAND,     // drag: pan the view
    TEXT,     // click, type, Enter
    DATE,     // click: text with today's date
    LINE,     // drag: a straight line
    PEN,      // drag: freehand ink
    STAMP,    // click: place the chosen stamp
    SNAPSHOT, // drag a box: copy that part of the page as a new stamp
};

// What an imported stamp does when a stamp of the same name is already there.
enum class ImportClash
{
    REPLACE,   // takes its place (same position and key)
    KEEP_BOTH, // added as "name (2)"
    SKIP,
};

constexpr int MAX_STAMP_TEXT = 512;
constexpr int MAX_STAMP_NAME = 128;

struct Tools
{
    Tool tool = Tool::SELECT;
    int stamp_index = -1; // Tool::STAMP: which stamp
    Color color;
    double text_size = 10.0;
    double line_width = 1.5;

    Settings settings;
    std::vector<Stamp> stamps;
    std::vector<Texture> previews; // one per stamp
    // The Date tool's ghost: today's date as it will be placed, and where its texture's
    // top-left corner is from the click point, in its pixels.
    Texture date_preview;
    double date_preview_scale = 0.0;
    float date_preview_x = 0.0f;
    float date_preview_y = 0.0f;
    std::string date_preview_key; // text, size, colour and scale it was made for
    double previews_scale = 0.0;  // pixels per point the previews were made at
    bool stamps_changed = false;  // save the stamps file and rebuild previews

    FontFiles font_files;
    PdfFont font;
    bool font_loaded = false;
    // The same font (Arial) in Dear ImGui, for typing new text as it will look; and its size
    // in Dear ImGui per point of font size (ImGui sizes a font by ascent plus descent, PDF by
    // its em). nullptr / 0 until known.
    ImFont* typing_font = nullptr;
    float typing_font_ratio = 0.0f;

    // "Save as stamp": the markups to save, waiting for a name.
    bool naming_stamp = false;
    std::vector<Markup> stamp_source;
    char stamp_name[MAX_STAMP_NAME] = {};

    // "New signature": strokes drawn on the pad, in points from its top-left corner.
    bool show_signature = false;
    bool signing = false; // the mouse is down on the pad
    std::vector<std::vector<Point>> signature_strokes;
    char signature_name[MAX_STAMP_NAME] = {};

    // Concepts for readable previews on dark panels (branch next, --preview-style n): 0 as
    // drawn, 1 a light halo around the ink, 2 lighter ink, 3 a cream card, 4 a grey card,
    // 5 and 6 a slightly and a clearly lighter panel.
    int preview_style = 0;
    bool drag_scrolling = false; // the panel is scrolling under a dragged stamp: keep drawing
    int rename_index = -1;       // stamp being renamed from the panel
    int delete_index = -1;       // stamp waiting for "Delete?" to be answered
    char rename_buffer[MAX_STAMP_NAME] = {};

    // Export: which stamps go (one flag per stamp); export_request asks the main window for
    // the file (its save dialog), then it writes them.
    bool show_export = false;
    std::vector<uint8_t> export_choice;
    bool export_request = false;

    // Import: the stamps read from a file, which to take, and what each name clash does.
    bool show_import = false;
    std::string import_path;
    std::vector<Stamp> import_stamps;
    std::vector<uint8_t> import_choice;
    std::vector<ImportClash> import_clash;

    // The stamp Properties window: the stamp being edited (-1: closed), its name and author.
    int properties_index = -1;
    bool open_stamp_properties = false;
    char properties_name[MAX_STAMP_NAME] = {};
    char properties_author[MAX_STAMP_NAME] = {};

    // The Properties window: one for the app, showing the active tab's selection.
    bool show_properties = false;
    bool open_properties = false;  // open it next to the selection once the page is laid out
    bool place_properties = false; // move it to (properties_x, properties_y) next frame
    float properties_x = 0.0f;
    float properties_y = 0.0f;
    float properties_pivot_x = 0.0f; // 1: the point is its top-right corner, 0: top-left
    float properties_rect[4] = {};   // where it was last drawn: x0 y0 x1 y1, screen pixels

    bool open_colors = false; // open the colour row next frame (--test-colors)
    bool show_settings = false;
    int settings_theme = 0; // the Theme picked in the settings dialog
    int theme_before = 0;   // the Theme when the dialog opened, for Cancel
    int theme_request = -1; // a Theme to switch to before the next frame, or -1
    char author[MAX_STAMP_NAME] = {};
    char date_format[MAX_STAMP_NAME] = {};
};

// Loads settings and stamps (defaults if there is no file) and the text font.
void tools_init(Tools& tools);

// Frees the preview textures.
void tools_shutdown(Tools& tools);

// Switches tool. Picking a stamp also sets Tool::STAMP.
void tools_select(Tools& tools, Tool tool);
void tools_select_stamp(Tools& tools, int index);

// The toolbar buttons for the tools (part of the main toolbar).
void tools_draw_toolbar(Tools& tools);

// The colour and sizes for new markups (part of the main toolbar, after the tools).
void tools_draw_options(Tools& tools);

// Keys 1-9 pick the first nine stamps, Escape goes back to Select. Only when no text field
// has the keyboard. The tools have no keys (owner's choice).
void tools_handle_keys(Tools& tools);

// The stamps panel: number, name and preview of each stamp; click to use, drag to reorder,
// right click to rename or delete. A button in its header folds it to a strip (the settings
// remember it; see tools_stamps_panel_collapsed).
void tools_draw_stamps_panel(Tools& tools, ID3D11Device* device, double dpi_scale);

// Settings, the name question for "Save as stamp" and the signature pad. Call once per frame.
void tools_draw_dialogs(Tools& tools);

// Opens the Export window: pick stamps, then the main window asks for the file.
void tools_begin_export(Tools& tools);

// The stamps chosen in the Export window.
void tools_export_choice(const Tools& tools, std::vector<Stamp>& stamps);

// Opens the Import window for the stamps read from path.
void tools_begin_import(Tools& tools, const std::string& path, const std::vector<Stamp>& stamps);

// Opens the Properties window for the stamp at index: its name and its own author.
void tools_stamp_properties(Tools& tools, int index);

// True if the stamps panel is folded to a strip.
bool tools_stamps_panel_collapsed(const Tools& tools);

// Opens the signature pad: sign with the mouse or a pen, and it is saved as an ink stamp.
void tools_new_signature(Tools& tools);

// Starts "Save as stamp" for these markups (asks for a name).
void tools_save_as_stamp(Tools& tools, const std::vector<Markup>& markups);
