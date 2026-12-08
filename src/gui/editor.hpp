#pragma once

#include "gui/texture.hpp"
#include "gui/viewer.hpp"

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
    bool deleted = false; // unsaved delete
    bool selected = false;
    bool selectable = true; // false for links, form fields and popups: drawn, not edited

    Texture texture;
    double texture_dpi = 0.0; // render resolution it was made at (zoom and monitor scale)
    IntRect texture_area;     // page pixels at texture_dpi
    bool texture_failed = false;
};

struct DocumentTab
{
    Viewer viewer;
    std::vector<EditorMarkup> markups;
    bool allow_editing = false; // allow editing markups that were in the file
    bool dirty = false;         // unsaved changes
    bool drag_armed = false;    // left button went down on a selected editable markup
    float drag_done_x = 0.0f;   // drag distance already applied, pixels
    float drag_done_y = 0.0f;
    bool show_properties = false;
    int id = 0; // unique per tab, for ImGui
};

// Opens a document into the tab. Logs and returns false if it can't be opened; the tab is
// unchanged then.
bool editor_open(DocumentTab& tab, const std::string& path);

// Closes the document and frees all textures.
void editor_close(DocumentTab& tab);

// Draws the tab's page view with its markups and handles the mouse and keys in it.
void editor_draw(DocumentTab& tab, ID3D11Device* device);

// The properties window for the selection, if show_properties is on.
void editor_draw_properties(DocumentTab& tab);

// Writes all unsaved changes to path (the same file, or a new one for Save As), then reopens
// it from disk. Logs and returns false on failure; nothing is lost then.
bool editor_save(DocumentTab& tab, const std::string& path);

// Deletes the selected markups that may be edited.
void editor_delete_selected(DocumentTab& tab);

// True if the markup may be moved or deleted.
bool editor_markup_editable(const DocumentTab& tab, const EditorMarkup& markup);

// The tab's label: file name, with " *" when there are unsaved changes.
std::string editor_title(const DocumentTab& tab);
