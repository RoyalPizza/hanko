#pragma once

#include "gui/texture.hpp"
#include "gui/tools.hpp"
#include "gui/viewer.hpp"
#include "stamp/markup.hpp"

#include <d3d11.h>

#include <string>
#include <vector>

// The editor for one open document (a tab): the page view plus its markups (annotations) as a
// layer on top, one texture each, so they can be hovered, selected, moved and deleted.
//
// Markups that were in the file when it was opened are read-only unless the tab's "allow
// editing existing markups" toggle is on.

struct EditorMarkup
{
    bool is_new = false; // placed since the file was opened or saved: markup holds it
    Markup markup;
    int number = 0; // object number; 0 if written directly into /Annots (then never editable)
    int generation = 0;
    size_t page_index = 0;
    const PdfObject* object = nullptr; // in the tab's document
    std::string kind;                  // /Subtype, e.g. "FreeText"
    std::string subject;
    std::string author;
    std::string created; // for showing: "YYYY-MM-DD HH:MM:SS"
    std::string modified;
    std::string contents;
    double x = 0.0; // box in display points (as the page is shown), before any move
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    double move_x = 0.0; // unsaved move, display points
    double move_y = 0.0;
    // Unsaved scale of an existing markup, about its box's top-left corner (before the move).
    // New markups are changed directly instead.
    double scale_x = 1.0;
    double scale_y = 1.0;
    bool reshaped = false; // a new markup resized since it was placed
    bool deleted = false;  // unsaved delete
    bool selected = false;
    bool selectable = true; // false for links, form fields and popups: drawn, not edited

    Texture texture;
    double texture_dpi = 0.0;        // the view's resolution it was made for (zoom, monitor)
    double texture_render_dpi = 0.0; // what it was rendered at: lower for very big markups
    IntRect texture_area;            // page pixels at texture_render_dpi
    bool texture_failed = false;
};

// A blank page added in memory, as the undo history keeps it: where it is and the page.
struct UndoPage
{
    size_t index = 0;
    PdfPage page;
};

// The tab's unsaved changes at one moment, for undo and redo: the markups (without their
// textures), the blank pages added, and whether anything was unsaved.
struct UndoState
{
    std::vector<EditorMarkup> markups;
    std::vector<UndoPage> pages;
    bool dirty = false;
};

constexpr size_t MAX_UNDO_STEPS = 100;

// The handles on the selection's box, and on a new line's two ends.
enum class Handle
{
    NONE,
    TOP_LEFT,
    TOP,
    TOP_RIGHT,
    RIGHT,
    BOTTOM_RIGHT,
    BOTTOM,
    BOTTOM_LEFT,
    LEFT,
    LINE_START,
    LINE_END,
};

// A selected markup as it was when a resize started; the resize is applied to this each frame.
struct ResizeStart
{
    size_t index = 0; // in DocumentTab::markups
    Markup markup;    // new markups: with x and y on the page, including the move
    double move_x = 0.0;
    double move_y = 0.0;
    double scale_x = 1.0;
    double scale_y = 1.0;
};

struct DocumentTab
{
    Viewer viewer;
    std::vector<EditorMarkup> markups;
    bool allow_editing = false; // allow editing markups that were in the file
    bool dirty = false;         // unsaved changes
    bool drag_armed = false;    // left button went down on a selected editable markup
    bool drag_recorded = false; // this drag's move is already a step in the undo history
    float drag_done_x = 0.0f;   // drag distance already applied, pixels
    float drag_done_y = 0.0f;

    // Resizing the selection by one of its handles. The box is in display points on
    // resize_page, as it was when the drag started.
    Handle resize_handle = Handle::NONE;
    bool resize_recorded = false; // this resize is already a step in the undo history
    size_t resize_page = 0;
    double resize_box[4] = {};    // x0 y0 x1 y1
    double resize_offset_x = 0.0; // from the mouse to the handle's point, display points
    double resize_offset_y = 0.0;
    std::vector<ResizeStart> resize_start;
    int id = 0; // unique per tab, for ImGui

    // Text tool: typing a new text markup at a display point.
    bool typing = false;
    bool typing_focus = false;
    size_t typing_page = 0;
    double typing_x = 0.0;
    double typing_y = 0.0;
    char typing_text[MAX_STAMP_TEXT] = {};

    // Line and Pen tools: the stroke being drawn, in display points, and which tool drew it.
    bool drawing = false;
    Tool drawing_tool = Tool::SELECT;
    size_t drawing_page = 0;

    // The page right-clicked for the page menu.
    size_t menu_page = 0;

    // Undo and redo: the states before each change (newest last) and the ones undone.
    // Emptied when the file is opened or saved.
    std::vector<UndoState> undo;
    std::vector<UndoState> redo;
    bool recording_paused = false; // inside one change made of several (a stamp's markups)
    std::vector<Point> drawing_points;
};

// Opens a document into the tab. Logs and returns false if it can't be opened; the tab is
// unchanged then.
bool editor_open(DocumentTab& tab, const std::string& path);

// Closes the document and frees all textures.
void editor_close(DocumentTab& tab);

// Draws the tab's page view with its markups and handles the mouse and keys in it, using the
// current tool.
void editor_draw(DocumentTab& tab, Tools& tools, ID3D11Device* device);

// Opens the Properties window next to the selection (at the right edge if nothing is
// selected).
void editor_open_properties(DocumentTab& tab, Tools& tools);

// The Properties window for the tab's selection, if tools.show_properties is on.
void editor_draw_properties(DocumentTab& tab, Tools& tools);

// Writes all unsaved changes to path (the same file, or a new one for Save As), then reopens
// it from disk. Logs and returns false on failure; nothing is lost then.
bool editor_save(DocumentTab& tab, const std::string& path);

// Place new markups at a display point of a page, as the tools do. Text: left edge at x,
// vertically centred on y. Stamp: centred on (x, y). Line: from (x0, y0) to (x1, y1).
void editor_place_text(DocumentTab& tab, Tools& tools, size_t page, double x, double y,
                       const std::string& text, const char* subject);
void editor_place_date(DocumentTab& tab, Tools& tools, size_t page, double x, double y);
void editor_place_line(DocumentTab& tab, Tools& tools, size_t page, double x0, double y0,
                       double x1, double y1);
void editor_place_stamp(DocumentTab& tab, Tools& tools, int stamp_index, size_t page, double x,
                        double y);

// Places the text being typed (if any) and drops a stroke still being drawn. Call before
// saving, so what is on screen is what gets written.
void editor_finish_input(DocumentTab& tab, Tools& tools);

// Copies the box of a page (display points) as a snapshot and starts "Save as stamp" with it.
// Returns false if the box is too small or the page can't be read.
bool editor_snapshot(DocumentTab& tab, Tools& tools, size_t page, double x, double y, double width,
                     double height);

// Starts "Save as stamp" with the selected markups. Returns false if none can be used.
bool editor_save_selection_as_stamp(DocumentTab& tab, Tools& tools);

// Deletes the selected markups that may be edited.
void editor_delete_selected(DocumentTab& tab);

// For tests: the tab's unsaved changes as text (markups, added pages, the unsaved mark), the
// same for two moments exactly when undo would make them the same. The selection isn't in it.
std::string editor_state_text(const DocumentTab& tab);

// For tests: a point on screen (client pixels) to press on. spot -1 is the middle of the first
// selected markup; 0 and up are the selection's handles. Returns false if there is none.
bool editor_test_spot(const DocumentTab& tab, int spot, float& x, float& y);

// Keeps the tab's state before a change in the undo history (dropping the redo history), so
// undo can go back to it. Call before changing the markups or pages.
void editor_record_change(DocumentTab& tab);

// Undo goes back one change, redo forward again. Each does nothing if there is nothing to do.
bool editor_can_undo(const DocumentTab& tab);
bool editor_can_redo(const DocumentTab& tab);
void editor_undo(DocumentTab& tab);
void editor_redo(DocumentTab& tab);

// Inserts a blank page after page index after, the same size and orientation, as an unsaved
// change (written on save); markups on later pages move along. Shows the new page. Returns
// false if after isn't a page.
bool editor_insert_blank_page(DocumentTab& tab, size_t after);

// Resizes the selection as if the handle were dragged by (dx, dy) display points. Returns false
// if the selection has no such handle.
bool editor_resize_selection(DocumentTab& tab, Tools& tools, Handle handle, double dx, double dy);

// The number of selected markups (not counting deleted ones).
int editor_selected_count(const DocumentTab& tab);

// True if the markup may be moved or deleted.
bool editor_markup_editable(const DocumentTab& tab, const EditorMarkup& markup);

// The document's file name, without its folder.
std::string editor_file_name(const DocumentTab& tab);

// The same, with a long file name shortened in the middle: the tab label, so more tabs fit.
std::string editor_short_title(const DocumentTab& tab);
