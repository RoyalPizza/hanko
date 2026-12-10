#include "gui/editor.hpp"

#include "file.hpp"
#include "log.hpp"
#include "pdf/pdf_date.hpp"
#include "pdf/pdf_pages.hpp"
#include "pdf/pdf_text.hpp"
#include "stamp/markup.hpp"
#include "stamp/snapshot.hpp"

#include "imgui.h"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <ctime>

constexpr double DISPLAY_DPI = 72.0;
constexpr int MARKUP_RENDERS_PER_FRAME = 64;
constexpr float HIT_MARGIN = 3.0f; // pixels around a markup that still count as on it
constexpr float OUTLINE_GAP = 2.0f;
constexpr float SELECTED_THICKNESS = 2.0f;
constexpr ImU32 HOVER_COLOR = IM_COL32(80, 150, 255, 160);
constexpr ImU32 SELECTED_COLOR = IM_COL32(30, 110, 255, 255);
constexpr ImU32 READ_ONLY_COLOR = IM_COL32(230, 150, 30, 255);
constexpr const char* CONTEXT_MENU = "markup menu";
constexpr const char* PAGE_MENU = "page menu";
constexpr double PEN_STEP = 0.5;               // display points between recorded pen points
constexpr double MIN_LINE_LENGTH = 1.0;        // display points
constexpr const char* TYPING_EMPTY_TEXT = "M"; // the box's size before anything is typed
constexpr float TYPING_SPARE_EMS = 2.0f;       // room for the next letters, in font sizes
constexpr const char* TYPING_MEASURE_TEXT = "Hamburgefonstiv";
constexpr float TYPING_MEASURE_SIZE = 100.0f;
constexpr float GHOST_ALPHA = 0.6f;
constexpr float PROPERTIES_LABEL_WIDTH = 80.0f;  // at 100% display scale
constexpr float PROPERTIES_VALUE_WIDTH = 240.0f; // long text wraps at this width
constexpr float PROPERTIES_HEIGHT = 240.0f;      // about its height, to keep it on screen
constexpr float PROPERTIES_GAP = 16.0f;          // between the selection and the window
constexpr float PROPERTIES_MARGIN = 40.0f;
constexpr size_t SHORT_NAME_START = 12; // characters kept before "..." in a shortened name
constexpr size_t SHORT_NAME_END = 9;    // and after it (the end often tells files apart)
constexpr unsigned char UTF8_CONTINUATION_MASK = 0xC0; // a continuation byte is 10xxxxxx
constexpr unsigned char UTF8_CONTINUATION = 0x80;
constexpr float HANDLE_SIZE = 7.0f;       // pixels, at 100% display scale
constexpr float HANDLE_HIT_MARGIN = 2.0f; // pixels around a handle that still count as on it
constexpr ImU32 HANDLE_FILL = IM_COL32(255, 255, 255, 255);
constexpr double MAX_PLACE_COORDINATE = 1.0e6; // display points
constexpr double MAX_MARKUP_TEXTURE_PIXELS = 16.0 * 1024 * 1024;
constexpr double MAX_MARKUP_TEXTURE_SIDE = 8192.0; // D3D11 allows 16384; half keeps memory sane
constexpr double MIN_SNAPSHOT_SIZE = 4.0;          // display points, each side
constexpr double MIN_RESIZE_SIZE = 4.0;   // display points: a box isn't resized smaller than this
constexpr float SMALL_BOX_HANDLES = 4.0f; // a box smaller than this many handle reaches is small

// Annotation kinds that aren't markups a user places: links, form fields, popup notes. They
// are still drawn (the page is rendered without annotations), but can't be selected.
constexpr const char* NOT_MARKUPS[] = { "Link", "Widget", "Popup" };

// A handle of the selection and where it is on screen.
struct HandleSpot
{
    Handle handle = Handle::NONE;
    ImVec2 position;
};

static void load_markups(DocumentTab& tab);
static void add_new_markup(DocumentTab& tab, const Markup& markup);
static void handle_tool(DocumentTab& tab, Tools& tools, int hovered);
static void draw_tool_feedback(DocumentTab& tab, Tools& tools);
static void finish_typing(DocumentTab& tab, Tools& tools);
static void draw_date_ghost(const Tools& tools, ImDrawList* draw, float scale);
static void draw_typing_field(DocumentTab& tab, Tools& tools, ImDrawList* draw, float scale);
static float typing_font_ratio(Tools& tools);
static void handle_snapshot_tool(DocumentTab& tab, Tools& tools, bool clicked, size_t page,
                                 double x, double y);
static const char* markup_kind_name(MarkupKind kind);
static Markup new_markup(const Tools& tools, MarkupKind kind, const char* subject,
                         size_t page_index);
static bool selection_as_markups(DocumentTab& tab, const PdfFont& font,
                                 std::vector<Markup>& markups);
static void free_markup_textures(DocumentTab& tab);
static void capture_state(const DocumentTab& tab, UndoState& state);
static void restore_state(DocumentTab& tab, const UndoState& state);
static void update_markup_texture(DocumentTab& tab, EditorMarkup& markup, Tools& tools,
                                  ID3D11Device* device, int& renders_left);
static void markup_screen_rect(const DocumentTab& tab, const EditorMarkup& markup, ImVec2& min,
                               ImVec2& max);
static int markup_under_mouse(const DocumentTab& tab);
static bool selection_box(const DocumentTab& tab, size_t& page, double box[4], bool& has_text,
                          int& single_new_line);
static void selection_handles(const DocumentTab& tab, std::vector<HandleSpot>& spots);
static Handle handle_under_mouse(const DocumentTab& tab);
static bool handle_point(const DocumentTab& tab, Handle handle, double& x, double& y);
static void begin_resize(DocumentTab& tab, Handle handle);
static void apply_resize(DocumentTab& tab, Tools& tools, double x, double y);
static void scale_selection(DocumentTab& tab, Tools& tools, double x, double y);
static bool same_shapes(const std::vector<EditorMarkup>& a, const std::vector<EditorMarkup>& b);
static void push_undo(DocumentTab& tab, const UndoState& state);
static void set_new_markup_shape(EditorMarkup& entry, const Markup& shape);
static void mouse_on_page(const DocumentTab& tab, size_t page, double& x, double& y);
static ImGuiMouseCursor handle_cursor(Handle handle);
static void handle_mouse(DocumentTab& tab, Tools& tools, int hovered);
static void handle_keys(DocumentTab& tab);
static void draw_markups(DocumentTab& tab, Tools& tools, ID3D11Device* device, int hovered);
static void draw_handles(DocumentTab& tab);
static void draw_context_menu(DocumentTab& tab, Tools& tools);
static void draw_page_menu(DocumentTab& tab);
static void clear_selection(DocumentTab& tab);
static void stop_dragging(DocumentTab& tab);
static bool any_selected_editable(const DocumentTab& tab);
static std::string text_value(PdfDocument& document, const PdfObject& object, const char* key);
static std::string file_name(const std::string& path);
static std::string shorten_name(const std::string& name);
static bool usable_point(double x, double y);

bool editor_open(DocumentTab& tab, const std::string& path)
{
    Viewer viewer;
    viewer.dpi_scale = tab.viewer.dpi_scale;
    clock_t started = clock();
    if (!viewer_open(viewer, path))
    {
        log_error("can't open %s", path.c_str());
        return false;
    }

    editor_close(tab);
    tab.viewer = std::move(viewer);
    tab.dirty = false;
    tab.drag_armed = false;
    tab.resize_handle = Handle::NONE;
    tab.resize_start.clear();
    tab.typing = false;
    tab.typing_text[0] = '\0';
    tab.drawing = false;
    tab.drawing_points.clear();
    load_markups(tab);
    tab.undo.clear();
    tab.redo.clear();
    const PdfDocument& document = tab.viewer.document;
    log_info("opened %s: %zu bytes, %zu pages, %zu markups, %s xref, %llu ms", path.c_str(),
             document.data.size(), document.pages.size(), tab.markups.size(),
             document.last_xref_is_stream ? "stream" : "table",
             (unsigned long long)((clock() - started) * 1000 / CLOCKS_PER_SEC));
    return true;
}

void editor_close(DocumentTab& tab)
{
    if (tab.viewer.open)
    {
        log_info("closed %s%s", tab.viewer.path.c_str(),
                 tab.dirty ? " (unsaved changes dropped)" : "");
    }
    free_markup_textures(tab);
    tab.markups.clear();
    tab.undo.clear();
    tab.redo.clear();
    viewer_close(tab.viewer);
    tab.dirty = false;
    tab.drag_armed = false;
    tab.resize_handle = Handle::NONE;
    tab.resize_start.clear();
}

std::string editor_file_name(const DocumentTab& tab)
{
    return file_name(tab.viewer.path);
}

std::string editor_short_title(const DocumentTab& tab)
{
    std::string name = shorten_name(file_name(tab.viewer.path));
    return tab.dirty ? name + " *" : name;
}

int editor_selected_count(const DocumentTab& tab)
{
    int count = 0;
    for (const EditorMarkup& markup : tab.markups)
    {
        count += markup.selected && !markup.deleted ? 1 : 0;
    }
    return count;
}

bool editor_markup_editable(const DocumentTab& tab, const EditorMarkup& markup)
{
    if (markup.is_new)
    {
        return true;
    }
    return markup.selectable && markup.number > 0 && tab.allow_editing;
}

void editor_draw(DocumentTab& tab, Tools& tools, ID3D11Device* device)
{
    tab.viewer.left_button_pans = tools.tool == Tool::HAND;
    if (!viewer_begin(tab.viewer, device))
    {
        return;
    }

    int hovered = tools.tool == Tool::SELECT ? markup_under_mouse(tab) : -1;
    if (tools.tool == Tool::SELECT)
    {
        handle_mouse(tab, tools, hovered);
    }
    else
    {
        stop_dragging(tab);
        handle_tool(tab, tools, hovered);
    }
    // Another tool picked while typing places the text; Escape drops it.
    if (tools.tool != Tool::TEXT && tab.typing)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            tab.typing = false;
            tab.typing_text[0] = '\0';
        }
        else
        {
            finish_typing(tab, tools);
        }
    }
    if (tab.drawing && tools.tool != tab.drawing_tool)
    {
        tab.drawing = false;
        tab.drawing_points.clear();
    }
    handle_keys(tab);
    draw_markups(tab, tools, device, hovered);
    if (tools.tool == Tool::SELECT)
    {
        draw_handles(tab);
    }
    draw_tool_feedback(tab, tools);
    draw_context_menu(tab, tools);
    draw_page_menu(tab);
    viewer_end(tab.viewer);
}

void editor_delete_selected(DocumentTab& tab)
{
    stop_dragging(tab);
    if (any_selected_editable(tab))
    {
        editor_record_change(tab);
    }
    for (EditorMarkup& markup : tab.markups)
    {
        if (markup.selected && !markup.deleted && editor_markup_editable(tab, markup))
        {
            markup.deleted = true;
            markup.selected = false;
            texture_destroy(markup.texture);
            tab.dirty = true;
        }
    }
}

void editor_record_change(DocumentTab& tab)
{
    if (tab.recording_paused)
    {
        return;
    }
    UndoState state;
    capture_state(tab, state);
    push_undo(tab, state);
}

static void push_undo(DocumentTab& tab, const UndoState& state)
{
    tab.undo.push_back(state);
    if (tab.undo.size() > MAX_UNDO_STEPS)
    {
        tab.undo.erase(tab.undo.begin());
    }
    tab.redo.clear();
}

bool editor_can_undo(const DocumentTab& tab)
{
    return !tab.undo.empty();
}

bool editor_can_redo(const DocumentTab& tab)
{
    return !tab.redo.empty();
}

void editor_undo(DocumentTab& tab)
{
    if (tab.undo.empty())
    {
        return;
    }
    UndoState now;
    capture_state(tab, now);
    tab.redo.push_back(now);
    restore_state(tab, tab.undo.back());
    tab.undo.pop_back();
    log_info("undo in %s (%zu more)", tab.viewer.path.c_str(), tab.undo.size());
}

void editor_redo(DocumentTab& tab)
{
    if (tab.redo.empty())
    {
        return;
    }
    UndoState now;
    capture_state(tab, now);
    tab.undo.push_back(now);
    restore_state(tab, tab.redo.back());
    tab.redo.pop_back();
    log_info("redo in %s (%zu more)", tab.viewer.path.c_str(), tab.redo.size());
}

bool editor_insert_blank_page(DocumentTab& tab, size_t after)
{
    if (after < tab.viewer.document.pages.size())
    {
        editor_record_change(tab);
    }
    int index = pdf_pages_insert_blank(tab.viewer.document, after);
    if (index < 0)
    {
        return false;
    }

    // Everything on the pages after it moves one page on.
    size_t inserted = (size_t)index;
    viewer_page_inserted(tab.viewer, inserted);
    for (EditorMarkup& markup : tab.markups)
    {
        if (markup.page_index >= inserted)
        {
            markup.page_index++;
        }
        if (markup.markup.page_index >= inserted)
        {
            markup.markup.page_index++;
        }
    }
    size_t* tab_pages[] = { &tab.resize_page, &tab.typing_page, &tab.drawing_page,
                            &tab.menu_page };
    for (size_t* page : tab_pages)
    {
        if (*page >= inserted)
        {
            (*page)++;
        }
    }
    tab.dirty = true;
    tab.viewer.page_request = index;
    log_info("added a blank page after page %zu of %s", after + 1, tab.viewer.path.c_str());
    return true;
}

bool editor_resize_selection(DocumentTab& tab, Tools& tools, Handle handle, double dx, double dy)
{
    double x = 0.0;
    double y = 0.0;
    if (!handle_point(tab, handle, x, y))
    {
        return false;
    }
    begin_resize(tab, handle);
    apply_resize(tab, tools, x + dx, y + dy);
    tab.resize_handle = Handle::NONE;
    tab.resize_start.clear();
    return true;
}

bool editor_save(DocumentTab& tab, const std::string& path)
{
    std::vector<MarkupChange> changes;
    std::vector<Markup> added;
    time_t now = time(nullptr);
    for (const EditorMarkup& markup : tab.markups)
    {
        bool moved = markup.move_x != 0.0 || markup.move_y != 0.0;
        bool scaled = markup.scale_x != 1.0 || markup.scale_y != 1.0;
        if (markup.is_new)
        {
            if (!markup.deleted)
            {
                Markup placed = markup.markup;
                placed.x = markup.x + markup.move_x;
                placed.y = markup.y + markup.move_y;
                if (moved || markup.reshaped)
                {
                    placed.modified = now;
                }
                added.push_back(placed);
            }
            continue;
        }
        if (markup.number <= 0 || (!markup.deleted && !moved && !scaled))
        {
            continue;
        }
        MarkupChange change;
        change.number = markup.number;
        change.generation = markup.generation;
        change.page_index = markup.page_index;
        change.deleted = markup.deleted;
        change.move_x = markup.move_x;
        change.move_y = markup.move_y;
        change.box_x = markup.x;
        change.box_y = markup.y;
        change.scale_x = markup.scale_x;
        change.scale_y = markup.scale_y;
        changes.push_back(change);
    }

    size_t deleted = 0;
    for (const MarkupChange& change : changes)
    {
        deleted += change.deleted ? 1 : 0;
    }
    size_t new_pages = 0;
    for (const PdfPage& page : tab.viewer.document.pages)
    {
        new_pages += page.inserted ? 1 : 0;
    }
    log_info("saving %s: %zu new markups, %zu changed, %zu deleted, %zu blank pages", path.c_str(),
             added.size(), changes.size() - deleted, deleted, new_pages);

    std::vector<uint8_t> out;
    if (changes.empty() && added.empty() && new_pages == 0)
    {
        // Nothing changed: Save does nothing; Save As copies the file as it is.
        if (file_same(path, tab.viewer.path))
        {
            tab.dirty = false;
            return true;
        }
        out = tab.viewer.document.data;
    }
    else if (!markup_write(tab.viewer.document, added, changes, now, out))
    {
        return false;
    }
    if (!file_write_all(path, out))
    {
        return false;
    }
    log_info("saved %s: %zu bytes (%zu appended)", path.c_str(), out.size(),
             out.size() - tab.viewer.document.data.size());
    tab.dirty = false; // saved: reopening below drops nothing

    // Reopen from disk so the view shows exactly what was saved; keep the zoom and position.
    double zoom = tab.viewer.zoom;
    float scroll_x = tab.viewer.scroll_x;
    float scroll_y = tab.viewer.scroll_y;
    bool allow_editing = tab.allow_editing;
    if (!editor_open(tab, path))
    {
        return false;
    }
    tab.allow_editing = allow_editing;
    tab.viewer.zoom = zoom;
    tab.viewer.zoom_request = ZoomRequest::NONE;
    tab.viewer.scroll_to_top = false;
    tab.viewer.scroll_request = true;
    tab.viewer.requested_scroll_x = scroll_x;
    tab.viewer.requested_scroll_y = scroll_y;
    return true;
}

void editor_open_properties(DocumentTab& tab, Tools& tools)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    float scale = (float)tab.viewer.dpi_scale;
    float width = (PROPERTIES_LABEL_WIDTH + PROPERTIES_VALUE_WIDTH) * scale +
                  4.0f * ImGui::GetStyle().WindowPadding.x;
    float height = PROPERTIES_HEIGHT * scale;
    float right = viewport->WorkPos.x + viewport->WorkSize.x;
    float bottom = viewport->WorkPos.y + viewport->WorkSize.y;

    // The selection's box on screen.
    bool found = false;
    ImVec2 box_min(0.0f, 0.0f);
    ImVec2 box_max(0.0f, 0.0f);
    for (const EditorMarkup& markup : tab.markups)
    {
        if (!markup.selected || markup.deleted ||
            !viewer_page_visible(tab.viewer, markup.page_index))
        {
            continue;
        }
        ImVec2 min;
        ImVec2 max;
        markup_screen_rect(tab, markup, min, max);
        box_min = found ? ImVec2(std::fmin(box_min.x, min.x), std::fmin(box_min.y, min.y)) : min;
        box_max = found ? ImVec2(std::fmax(box_max.x, max.x), std::fmax(box_max.y, max.y)) : max;
        found = true;
    }

    // Right of the selection, or left of it if there is no room; else at the right edge.
    float gap = PROPERTIES_GAP * scale;
    tools.properties_pivot_x = 0.0f;
    tools.properties_x = box_max.x + gap;
    tools.properties_y = box_min.y;
    if (!found)
    {
        tools.properties_x = right - width - PROPERTIES_MARGIN * scale;
        tools.properties_y = viewport->WorkPos.y + viewport->WorkSize.y * 0.25f;
    }
    else if (tools.properties_x + width > right && box_min.x - gap - width >= viewport->WorkPos.x)
    {
        tools.properties_pivot_x = 1.0f;
        tools.properties_x = box_min.x - gap;
    }
    else if (tools.properties_x + width > right)
    {
        tools.properties_x = right - width - PROPERTIES_MARGIN * scale;
    }
    tools.properties_y =
        std::fmax(viewport->WorkPos.y, std::fmin(tools.properties_y, bottom - height));
    tools.place_properties = true;
    tools.show_properties = true;
}

void editor_draw_properties(DocumentTab& tab, Tools& tools)
{
    // Opened from the command line: wait until the page is laid out, so the selection's place
    // on screen is known.
    const Viewer& viewer = tab.viewer;
    bool laid_out = viewer.view_width > 0.0f && viewer.zoom_request == ZoomRequest::NONE &&
                    viewer.page_request < 0 && !viewer.scroll_request;
    if (tools.open_properties && laid_out)
    {
        editor_open_properties(tab, tools);
        tools.open_properties = false;
    }
    if (!tools.show_properties)
    {
        return;
    }
    if (tools.place_properties)
    {
        ImGui::SetNextWindowPos(ImVec2(tools.properties_x, tools.properties_y), ImGuiCond_Always,
                                ImVec2(tools.properties_pivot_x, 0.0f));
        tools.place_properties = false;
    }
    bool expanded =
        ImGui::Begin("Properties", &tools.show_properties,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImVec2 position = ImGui::GetWindowPos();
    ImVec2 size = ImGui::GetWindowSize();
    tools.properties_rect[0] = position.x;
    tools.properties_rect[1] = position.y;
    tools.properties_rect[2] = position.x + size.x;
    tools.properties_rect[3] = position.y + size.y;
    if (!expanded)
    {
        ImGui::End();
        return;
    }

    const EditorMarkup* selected = nullptr;
    int count = 0;
    for (const EditorMarkup& markup : tab.markups)
    {
        if (markup.selected && !markup.deleted)
        {
            selected = &markup;
            count++;
        }
    }

    if (count == 0)
    {
        ImGui::TextDisabled("Nothing selected.");
    }
    else if (count > 1)
    {
        ImGui::Text("%d markups selected.", count);
    }
    else if (ImGui::BeginTable("properties", 2, ImGuiTableFlags_SizingFixedFit))
    {
        float scale = (float)tab.viewer.dpi_scale;
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed,
                                PROPERTIES_LABEL_WIDTH * scale);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthFixed,
                                PROPERTIES_VALUE_WIDTH * scale);
        const char* labels[] = { "Kind", "Subject", "Author", "Created", "Modified", "Text" };
        const std::string* values[] = { &selected->kind,     &selected->subject,
                                        &selected->author,   &selected->created,
                                        &selected->modified, &selected->contents };
        for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", labels[i]);
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", values[i]->c_str());
        }
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Page");
        ImGui::TableNextColumn();
        ImGui::Text("%zu", selected->page_index + 1);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Editable");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(editor_markup_editable(tab, *selected) ? "yes" : "no (read-only)");
        ImGui::EndTable();
    }
    ImGui::End();
}

// Every markup on every page, with its box in display points and the details shown in
// Properties.
static void load_markups(DocumentTab& tab)
{
    PdfDocument& document = tab.viewer.document;
    std::vector<PdfAnnotation> annotations;
    for (size_t page_index = 0; page_index < document.pages.size(); page_index++)
    {
        pdf_page_annotations(document, page_index, annotations);
        Matrix to_display = pdf_render_page_matrix(document.pages[page_index], DISPLAY_DPI);
        for (const PdfAnnotation& annotation : annotations)
        {
            const PdfObject* subtype =
                pdf_dictionary_get_resolved(document, *annotation.object, "Subtype");
            std::string kind = subtype->type == PdfType::NAME ? subtype->text : "";
            bool is_markup = true;
            for (const char* other : NOT_MARKUPS)
            {
                is_markup = is_markup && kind != other;
            }

            EditorMarkup markup;
            markup.selectable = is_markup;
            markup.number = annotation.number;
            markup.generation = annotation.generation;
            markup.page_index = page_index;
            markup.object = annotation.object;
            markup.kind = kind;
            markup.subject = text_value(document, *annotation.object, "Subj");
            markup.author = text_value(document, *annotation.object, "T");
            markup.created =
                pdf_date_display(text_value(document, *annotation.object, "CreationDate"));
            markup.modified = pdf_date_display(text_value(document, *annotation.object, "M"));
            markup.contents = text_value(document, *annotation.object, "Contents");

            const std::array<double, 4>& rect = annotation.rect;
            Point corners[4] = { { rect[0], rect[1] },
                                 { rect[2], rect[1] },
                                 { rect[0], rect[3] },
                                 { rect[2], rect[3] } };
            double min_x = 1e300;
            double min_y = 1e300;
            double max_x = -1e300;
            double max_y = -1e300;
            for (Point corner : corners)
            {
                Point p = matrix_apply(to_display, corner);
                min_x = std::fmin(min_x, p.x);
                min_y = std::fmin(min_y, p.y);
                max_x = std::fmax(max_x, p.x);
                max_y = std::fmax(max_y, p.y);
            }
            markup.x = min_x;
            markup.y = min_y;
            markup.width = max_x - min_x;
            markup.height = max_y - min_y;
            tab.markups.push_back(markup);
        }
    }
}

static void free_markup_textures(DocumentTab& tab)
{
    for (EditorMarkup& markup : tab.markups)
    {
        texture_destroy(markup.texture);
        markup.texture_dpi = 0.0;
        markup.texture_failed = false;
    }
}

// Renders the markup's appearance at the current zoom, if it isn't already.
static void update_markup_texture(DocumentTab& tab, EditorMarkup& markup, Tools& tools,
                                  ID3D11Device* device, int& renders_left)
{
    Viewer& viewer = tab.viewer;
    double dpi = viewer_render_dpi(viewer);
    bool current = markup.texture_dpi == dpi;
    if (current && (markup.texture.view != nullptr || markup.texture_failed))
    {
        return;
    }
    if (renders_left <= 0)
    {
        viewer.busy = true;
        return;
    }
    renders_left--;

    // A markup bigger than a texture may be (or than is worth the memory) is rendered at a
    // lower resolution and drawn stretched.
    double render_dpi = dpi;
    double pixels_per_point = dpi / DISPLAY_DPI;
    double pixels = markup.width * markup.scale_x * pixels_per_point * markup.height *
                    markup.scale_y * pixels_per_point;
    double side = std::fmax(markup.width * markup.scale_x, markup.height * markup.scale_y) *
                  pixels_per_point;
    double reduce = 1.0;
    if (pixels > MAX_MARKUP_TEXTURE_PIXELS)
    {
        reduce = std::sqrt(MAX_MARKUP_TEXTURE_PIXELS / pixels);
    }
    if (side * reduce > MAX_MARKUP_TEXTURE_SIDE)
    {
        reduce = MAX_MARKUP_TEXTURE_SIDE / side;
    }
    render_dpi *= reduce;

    Bitmap bitmap;
    IntRect area;
    if (markup.is_new)
    {
        // Drawn at its own origin; its place on the page comes from x, y and the move.
        if (!tools.font_loaded && markup.markup.kind == MarkupKind::TEXT)
        {
            markup.texture_dpi = dpi;
            markup.texture_failed = true;
            return;
        }
        Markup local = markup.markup;
        local.x = 0.0;
        local.y = 0.0;
        markup_draw(local, tools.font, render_dpi / DISPLAY_DPI, bitmap, area);
    }
    else
    {
        pdf_render_annotation(viewer.document, viewer.cache, markup.page_index, *markup.object,
                              render_dpi, bitmap, area);
    }
    markup.texture_dpi = dpi;
    markup.texture_render_dpi = render_dpi;
    markup.texture_area = area;
    markup.texture_failed = bitmap.width == 0 || !texture_create(device, bitmap, markup.texture);
    if (markup.texture_failed)
    {
        texture_destroy(markup.texture);
    }
}

// The markup's box on screen, including any unsaved move and scale.
static void markup_screen_rect(const DocumentTab& tab, const EditorMarkup& markup, ImVec2& min,
                               ImVec2& max)
{
    const Viewer& viewer = tab.viewer;
    float corner_x = 0.0f;
    float corner_y = 0.0f;
    viewer_page_corner(viewer, markup.page_index, corner_x, corner_y);
    float scale = (float)viewer_pixels_per_point(viewer);
    min = { corner_x + (float)(markup.x + markup.move_x) * scale,
            corner_y + (float)(markup.y + markup.move_y) * scale };
    max = { min.x + (float)(markup.width * markup.scale_x) * scale,
            min.y + (float)(markup.height * markup.scale_y) * scale };
}

// The topmost markup under the mouse (later markups are drawn on top), or -1.
static int markup_under_mouse(const DocumentTab& tab)
{
    if (!viewer_mouse_in_pages(tab.viewer))
    {
        return -1;
    }

    ImVec2 mouse = ImGui::GetIO().MousePos;
    for (size_t i = tab.markups.size(); i-- > 0;)
    {
        const EditorMarkup& markup = tab.markups[i];
        if (markup.deleted || !markup.selectable ||
            !viewer_page_visible(tab.viewer, markup.page_index))
        {
            continue;
        }
        ImVec2 min;
        ImVec2 max;
        markup_screen_rect(tab, markup, min, max);
        if (mouse.x >= min.x - HIT_MARGIN && mouse.x <= max.x + HIT_MARGIN &&
            mouse.y >= min.y - HIT_MARGIN && mouse.y <= max.y + HIT_MARGIN)
        {
            return (int)i;
        }
    }
    return -1;
}

// The box around the selection in display points, if every selected markup is editable and
// on the same page. has_text: the selection holds text (it is then only scaled uniformly).
// single_new_line: the index of the selection's only markup if it is a new line, else -1.
static bool selection_box(const DocumentTab& tab, size_t& page, double box[4], bool& has_text,
                          int& single_new_line)
{
    int count = 0;
    has_text = false;
    single_new_line = -1;
    for (size_t i = 0; i < tab.markups.size(); i++)
    {
        const EditorMarkup& markup = tab.markups[i];
        if (!markup.selected || markup.deleted)
        {
            continue;
        }
        if (!editor_markup_editable(tab, markup) || (count > 0 && markup.page_index != page))
        {
            return false;
        }
        double x0 = markup.x + markup.move_x;
        double y0 = markup.y + markup.move_y;
        double x1 = x0 + markup.width * markup.scale_x;
        double y1 = y0 + markup.height * markup.scale_y;
        if (count == 0)
        {
            page = markup.page_index;
            box[0] = x0;
            box[1] = y0;
            box[2] = x1;
            box[3] = y1;
        }
        box[0] = std::fmin(box[0], x0);
        box[1] = std::fmin(box[1], y0);
        box[2] = std::fmax(box[2], x1);
        box[3] = std::fmax(box[3], y1);
        has_text = has_text || markup.kind == "FreeText";
        bool new_line = markup.is_new && markup.markup.kind == MarkupKind::LINE &&
                        !markup.markup.strokes.empty() && markup.markup.strokes[0].size() >= 2;
        single_new_line = count == 0 && new_line ? (int)i : -1;
        count++;
    }
    return count > 0 && box[2] > box[0] && box[3] > box[1];
}

// The selection's handles on screen: a new line alone has one at each end; otherwise the box
// has one at each corner and, without text, one in the middle of each edge.
static void selection_handles(const DocumentTab& tab, std::vector<HandleSpot>& spots)
{
    spots.clear();
    size_t page = 0;
    double box[4] = {};
    bool has_text = false;
    int line = -1;
    if (!selection_box(tab, page, box, has_text, line) || !viewer_page_visible(tab.viewer, page))
    {
        return;
    }

    float corner_x = 0.0f;
    float corner_y = 0.0f;
    viewer_page_corner(tab.viewer, page, corner_x, corner_y);
    float scale = (float)viewer_pixels_per_point(tab.viewer);
    if (line >= 0)
    {
        const EditorMarkup& markup = tab.markups[(size_t)line];
        const std::vector<Point>& stroke = markup.markup.strokes[0];
        Handle ends[2] = { Handle::LINE_START, Handle::LINE_END };
        for (size_t i = 0; i < 2 && i < stroke.size(); i++)
        {
            ImVec2 position(corner_x + (float)(markup.x + markup.move_x + stroke[i].x) * scale,
                            corner_y + (float)(markup.y + markup.move_y + stroke[i].y) * scale);
            spots.push_back({ ends[i], position });
        }
        return;
    }

    // On the outline drawn around the selection, OUTLINE_GAP outside the box.
    float x0 = corner_x + (float)box[0] * scale - OUTLINE_GAP;
    float y0 = corner_y + (float)box[1] * scale - OUTLINE_GAP;
    float x1 = corner_x + (float)box[2] * scale + OUTLINE_GAP;
    float y1 = corner_y + (float)box[3] * scale + OUTLINE_GAP;
    float middle_x = (x0 + x1) / 2.0f;
    float middle_y = (y0 + y1) / 2.0f;
    spots.push_back({ Handle::TOP_LEFT, ImVec2(x0, y0) });
    spots.push_back({ Handle::TOP_RIGHT, ImVec2(x1, y0) });
    spots.push_back({ Handle::BOTTOM_RIGHT, ImVec2(x1, y1) });
    spots.push_back({ Handle::BOTTOM_LEFT, ImVec2(x0, y1) });
    if (!has_text)
    {
        spots.push_back({ Handle::TOP, ImVec2(middle_x, y0) });
        spots.push_back({ Handle::RIGHT, ImVec2(x1, middle_y) });
        spots.push_back({ Handle::BOTTOM, ImVec2(middle_x, y1) });
        spots.push_back({ Handle::LEFT, ImVec2(x0, middle_y) });
    }
}

static Handle handle_under_mouse(const DocumentTab& tab)
{
    if (!viewer_mouse_in_pages(tab.viewer))
    {
        return Handle::NONE;
    }
    std::vector<HandleSpot> spots;
    selection_handles(tab, spots);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    float reach = HANDLE_SIZE * (float)tab.viewer.dpi_scale / 2.0f + HANDLE_HIT_MARGIN;

    // Inside a box only a few handles big, the mouse moves the selection; its handles are then
    // reached from outside the box.
    if (spots.size() >= 4)
    {
        ImVec2 min(spots[0].position.x + OUTLINE_GAP, spots[0].position.y + OUTLINE_GAP);
        ImVec2 max(spots[2].position.x - OUTLINE_GAP, spots[2].position.y - OUTLINE_GAP);
        bool inside = mouse.x > min.x && mouse.x < max.x && mouse.y > min.y && mouse.y < max.y;
        bool tiny_box =
            max.x - min.x < SMALL_BOX_HANDLES * reach || max.y - min.y < SMALL_BOX_HANDLES * reach;
        if (inside && tiny_box)
        {
            return Handle::NONE;
        }
    }
    for (const HandleSpot& spot : spots)
    {
        if (std::fabs(mouse.x - spot.position.x) <= reach &&
            std::fabs(mouse.y - spot.position.y) <= reach)
        {
            return spot.handle;
        }
    }
    return Handle::NONE;
}

// Where the handle is on the selection's box (or line), in display points. Returns false for a
// handle the selection doesn't have.
static bool handle_point(const DocumentTab& tab, Handle handle, double& x, double& y)
{
    size_t page = 0;
    double box[4] = {};
    bool has_text = false;
    int line = -1;
    if (!selection_box(tab, page, box, has_text, line))
    {
        return false;
    }
    bool line_end = handle == Handle::LINE_START || handle == Handle::LINE_END;
    bool edge = handle == Handle::TOP || handle == Handle::RIGHT || handle == Handle::BOTTOM ||
                handle == Handle::LEFT;
    if (handle == Handle::NONE || line_end != (line >= 0) || (edge && has_text))
    {
        return false;
    }
    if (line_end)
    {
        const EditorMarkup& markup = tab.markups[(size_t)line];
        Point end = markup.markup.strokes[0][handle == Handle::LINE_START ? 0 : 1];
        x = markup.x + markup.move_x + end.x;
        y = markup.y + markup.move_y + end.y;
        return true;
    }
    x = handle == Handle::TOP_LEFT || handle == Handle::LEFT || handle == Handle::BOTTOM_LEFT
            ? box[0]
            : (handle == Handle::TOP || handle == Handle::BOTTOM ? (box[0] + box[2]) / 2.0
                                                                 : box[2]);
    y = handle == Handle::TOP_LEFT || handle == Handle::TOP || handle == Handle::TOP_RIGHT
            ? box[1]
            : (handle == Handle::LEFT || handle == Handle::RIGHT ? (box[1] + box[3]) / 2.0
                                                                 : box[3]);
    return true;
}

// Remembers the selection as it is, so each frame of the drag scales from the same start.
static void begin_resize(DocumentTab& tab, Handle handle)
{
    bool has_text = false;
    int line = -1;
    tab.resize_start.clear();
    tab.resize_handle = Handle::NONE;
    if (!selection_box(tab, tab.resize_page, tab.resize_box, has_text, line))
    {
        return;
    }
    tab.resize_handle = handle;
    tab.resize_recorded = false; // recorded once it changes something: a click alone doesn't
    for (size_t i = 0; i < tab.markups.size(); i++)
    {
        const EditorMarkup& markup = tab.markups[i];
        if (!markup.selected || markup.deleted)
        {
            continue;
        }
        ResizeStart start;
        start.index = i;
        start.markup = markup.markup;
        start.markup.x = markup.x + markup.move_x;
        start.markup.y = markup.y + markup.move_y;
        start.move_x = markup.move_x;
        start.move_y = markup.move_y;
        start.scale_x = markup.scale_x;
        start.scale_y = markup.scale_y;
        tab.resize_start.push_back(start);
    }
}

// Scales the selection from its start as if the handle were at the display point (x, y).
static void apply_resize(DocumentTab& tab, Tools& tools, double x, double y)
{
    if (tab.resize_recorded)
    {
        scale_selection(tab, tools, x, y);
        return;
    }
    // The whole resize is one step, from the first frame that changes something: a handle
    // pushed against the smallest size, or only clicked, adds none.
    UndoState before;
    capture_state(tab, before);
    scale_selection(tab, tools, x, y);
    if (same_shapes(before.markups, tab.markups))
    {
        tab.dirty = before.dirty;
        return;
    }
    push_undo(tab, before);
    tab.resize_recorded = true;
}

static void scale_selection(DocumentTab& tab, Tools& tools, double x, double y)
{
    const double* box = tab.resize_box;
    double width = box[2] - box[0];
    double height = box[3] - box[1];
    double min_scale_x = std::fmin(1.0, MIN_RESIZE_SIZE / width);
    double min_scale_y = std::fmin(1.0, MIN_RESIZE_SIZE / height);
    // A uniform scale stops when a side reaches the minimum; a side already smaller than it
    // (a thin line) doesn't count, or nothing could shrink.
    double min_corner_scale = std::fmax(width > MIN_RESIZE_SIZE ? MIN_RESIZE_SIZE / width : 0.0,
                                        height > MIN_RESIZE_SIZE ? MIN_RESIZE_SIZE / height : 0.0);
    if (min_corner_scale == 0.0)
    {
        min_corner_scale = 1.0;
    }
    double origin_x = box[0];
    double origin_y = box[1];
    double scale_x = 1.0;
    double scale_y = 1.0;

    // Corners scale uniformly about the opposite corner: the mouse projected onto the diagonal.
    double anchor_x = box[0];
    double anchor_y = box[1];
    double dragged_x = box[2];
    double dragged_y = box[3];
    bool corner = false;
    switch (tab.resize_handle)
    {
        case Handle::NONE:
            return;

        case Handle::TOP_LEFT:
            anchor_x = box[2];
            anchor_y = box[3];
            dragged_x = box[0];
            dragged_y = box[1];
            corner = true;
            break;

        case Handle::TOP_RIGHT:
            anchor_x = box[0];
            anchor_y = box[3];
            dragged_x = box[2];
            dragged_y = box[1];
            corner = true;
            break;

        case Handle::BOTTOM_RIGHT:
            corner = true;
            break;

        case Handle::BOTTOM_LEFT:
            anchor_x = box[2];
            anchor_y = box[1];
            dragged_x = box[0];
            dragged_y = box[3];
            corner = true;
            break;

        case Handle::TOP:
            origin_y = box[3];
            scale_y = std::fmax(min_scale_y, (box[3] - y) / height);
            break;

        case Handle::RIGHT:
            scale_x = std::fmax(min_scale_x, (x - box[0]) / width);
            break;

        case Handle::BOTTOM:
            scale_y = std::fmax(min_scale_y, (y - box[1]) / height);
            break;

        case Handle::LEFT:
            origin_x = box[2];
            scale_x = std::fmax(min_scale_x, (box[2] - x) / width);
            break;

        case Handle::LINE_START:
        case Handle::LINE_END:
        {
            // A new line alone: the dragged end follows the mouse.
            const ResizeStart& start = tab.resize_start[0];
            Markup shape = start.markup;
            std::vector<Point>& stroke = shape.strokes[0];
            for (Point& p : stroke)
            {
                p.x += shape.x;
                p.y += shape.y;
            }
            stroke[tab.resize_handle == Handle::LINE_START ? 0 : 1] = { x, y };
            shape.x = 0.0;
            shape.y = 0.0;
            markup_fit_strokes(shape);
            shape.x -= start.move_x;
            shape.y -= start.move_y;
            set_new_markup_shape(tab.markups[start.index], shape);
            tab.dirty = true;
            return;
        }
    }
    if (corner)
    {
        double dx = dragged_x - anchor_x;
        double dy = dragged_y - anchor_y;
        double scale = ((x - anchor_x) * dx + (y - anchor_y) * dy) / (dx * dx + dy * dy);
        scale = std::fmax(scale, min_corner_scale);
        origin_x = anchor_x;
        origin_y = anchor_y;
        scale_x = scale;
        scale_y = scale;
    }

    for (const ResizeStart& start : tab.resize_start)
    {
        EditorMarkup& markup = tab.markups[start.index];
        if (markup.is_new)
        {
            Markup shape = start.markup;
            markup_scale(shape, tools.font, origin_x, origin_y, scale_x, scale_y);
            shape.x -= start.move_x;
            shape.y -= start.move_y;
            set_new_markup_shape(markup, shape);
            continue;
        }
        // The box corner moves with the scale about the origin; the scale itself compounds.
        markup.scale_x = start.scale_x * scale_x;
        markup.scale_y = start.scale_y * scale_y;
        markup.move_x = origin_x + (markup.x + start.move_x - origin_x) * scale_x - markup.x;
        markup.move_y = origin_y + (markup.y + start.move_y - origin_y) * scale_y - markup.y;
    }
    tab.dirty = true;
}

// A new markup takes a changed shape (box before its move) and is drawn again.
static void set_new_markup_shape(EditorMarkup& entry, const Markup& shape)
{
    entry.markup = shape;
    entry.x = shape.x;
    entry.y = shape.y;
    entry.width = shape.width;
    entry.height = shape.height;
    entry.reshaped = true;
    entry.texture_dpi = 0.0;
    entry.texture_failed = false;
}

// The mouse in display points of the page (it may be outside the page).
static void mouse_on_page(const DocumentTab& tab, size_t page, double& x, double& y)
{
    float corner_x = 0.0f;
    float corner_y = 0.0f;
    viewer_page_corner(tab.viewer, page, corner_x, corner_y);
    double scale = viewer_pixels_per_point(tab.viewer);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    x = (mouse.x - corner_x) / scale;
    y = (mouse.y - corner_y) / scale;
}

static ImGuiMouseCursor handle_cursor(Handle handle)
{
    switch (handle)
    {
        case Handle::NONE:
            return ImGuiMouseCursor_Arrow;
        case Handle::TOP_LEFT:
        case Handle::BOTTOM_RIGHT:
            return ImGuiMouseCursor_ResizeNWSE;
        case Handle::TOP_RIGHT:
        case Handle::BOTTOM_LEFT:
            return ImGuiMouseCursor_ResizeNESW;
        case Handle::TOP:
        case Handle::BOTTOM:
            return ImGuiMouseCursor_ResizeNS;
        case Handle::LEFT:
        case Handle::RIGHT:
            return ImGuiMouseCursor_ResizeEW;
        case Handle::LINE_START:
        case Handle::LINE_END:
            return ImGuiMouseCursor_ResizeAll;
    }
    return ImGuiMouseCursor_Arrow;
}

// Left click selects (Ctrl adds or removes), left drag on a handle resizes the selection, left
// drag on a selected editable markup moves the selection, right click opens the context menu.
static void handle_mouse(DocumentTab& tab, Tools& tools, int hovered)
{
    ImGuiIO& io = ImGui::GetIO();
    bool in_pages = viewer_mouse_in_pages(tab.viewer) && !ImGui::IsAnyItemActive();
    // Ctrl+click changes the selection, even on a handle.
    Handle handle = in_pages && !io.KeyCtrl ? handle_under_mouse(tab) : Handle::NONE;

    double handle_x = 0.0;
    double handle_y = 0.0;
    if (handle != Handle::NONE && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        handle_point(tab, handle, handle_x, handle_y))
    {
        begin_resize(tab, handle);
        double mouse_x = 0.0;
        double mouse_y = 0.0;
        mouse_on_page(tab, tab.resize_page, mouse_x, mouse_y);
        tab.resize_offset_x = handle_x - mouse_x;
        tab.resize_offset_y = handle_y - mouse_y;
    }
    else if (in_pages && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        if (hovered < 0)
        {
            if (!io.KeyCtrl)
            {
                clear_selection(tab);
            }
        }
        else
        {
            EditorMarkup& markup = tab.markups[(size_t)hovered];
            if (io.KeyCtrl)
            {
                markup.selected = !markup.selected;
            }
            else if (!markup.selected)
            {
                clear_selection(tab);
                markup.selected = true;
            }
            tab.drag_armed = markup.selected && any_selected_editable(tab);
            tab.drag_recorded = false;
            tab.drag_done_x = 0.0f;
            tab.drag_done_y = 0.0f;
        }
    }

    // Like a move, a resize starts past the drag threshold, so clicking a handle changes
    // nothing. The handle follows the mouse's movement, wherever on the handle it was grabbed.
    if (tab.resize_handle != Handle::NONE)
    {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            tab.resize_handle = Handle::NONE;
            tab.resize_start.clear();
        }
        else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        {
            // In display points, so zooming or scrolling during the drag doesn't upset it.
            double mouse_x = 0.0;
            double mouse_y = 0.0;
            mouse_on_page(tab, tab.resize_page, mouse_x, mouse_y);
            apply_resize(tab, tools, mouse_x + tab.resize_offset_x, mouse_y + tab.resize_offset_y);
        }
    }

    // A click only selects: the selection moves once the mouse has gone past ImGui's drag
    // threshold, and then follows it exactly (including the threshold distance).
    if (tab.drag_armed)
    {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            tab.drag_armed = false;
        }
        else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        {
            ImVec2 total = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
            float step_x = total.x - tab.drag_done_x;
            float step_y = total.y - tab.drag_done_y;
            tab.drag_done_x = total.x;
            tab.drag_done_y = total.y;
            double scale = viewer_pixels_per_point(tab.viewer);
            if (!tab.drag_recorded && (step_x != 0.0f || step_y != 0.0f))
            {
                editor_record_change(tab); // the whole drag is one step
                tab.drag_recorded = true;
            }
            for (EditorMarkup& markup : tab.markups)
            {
                if (markup.selected && !markup.deleted && editor_markup_editable(tab, markup) &&
                    (step_x != 0.0f || step_y != 0.0f))
                {
                    markup.move_x += step_x / scale;
                    markup.move_y += step_y / scale;
                    tab.dirty = true;
                }
            }
        }
    }

    if (in_pages && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hovered >= 0)
    {
        EditorMarkup& markup = tab.markups[(size_t)hovered];
        if (!markup.selected)
        {
            clear_selection(tab);
            markup.selected = true;
        }
        ImGui::OpenPopup(CONTEXT_MENU);
    }
    else if (in_pages && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        // Not on a markup: the page's own menu.
        ImVec2 mouse = ImGui::GetIO().MousePos;
        double x = 0.0;
        double y = 0.0;
        if (viewer_point_on_page(tab.viewer, mouse.x, mouse.y, tab.menu_page, x, y))
        {
            ImGui::OpenPopup(PAGE_MENU);
        }
    }

    // The cursor shows what a left drag would do. The viewer shows its own while panning.
    if (tab.viewer.panning)
    {
        return;
    }
    bool over_movable = hovered >= 0 && tab.markups[(size_t)hovered].selected &&
                        editor_markup_editable(tab, tab.markups[(size_t)hovered]);
    if (tab.resize_handle != Handle::NONE)
    {
        ImGui::SetMouseCursor(handle_cursor(tab.resize_handle));
    }
    else if (handle != Handle::NONE)
    {
        ImGui::SetMouseCursor(handle_cursor(handle));
    }
    else if ((tab.drag_armed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) || over_movable)
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
}

static void handle_keys(DocumentTab& tab)
{
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
        ImGui::GetIO().WantTextInput)
    {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete))
    {
        editor_delete_selected(tab);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        clear_selection(tab);
    }
}

// Each markup's texture over its page (moved markups at their new place), then outlines for
// the hovered and selected ones.
static void draw_markups(DocumentTab& tab, Tools& tools, ID3D11Device* device, int hovered)
{
    Viewer& viewer = tab.viewer;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    int renders_left = MARKUP_RENDERS_PER_FRAME;
    float scale = (float)viewer_pixels_per_point(viewer);

    for (size_t i = 0; i < tab.markups.size(); i++)
    {
        EditorMarkup& markup = tab.markups[i];
        if (markup.deleted)
        {
            continue;
        }
        if (!viewer_page_visible(viewer, markup.page_index))
        {
            texture_destroy(markup.texture);
            markup.texture_dpi = 0.0;
            markup.texture_failed = false;
            continue;
        }

        update_markup_texture(tab, markup, tools, device, renders_left);
        if (markup.texture.view != nullptr && markup.texture_dpi > 0.0)
        {
            float corner_x = 0.0f;
            float corner_y = 0.0f;
            viewer_page_corner(viewer, markup.page_index, corner_x, corner_y);
            // A texture from an older zoom is scaled until it is rendered again. New markups
            // are drawn at their own origin, so their box position is added.
            float factor = (float)(viewer_render_dpi(viewer) / markup.texture_render_dpi);
            float offset_x = (float)markup.move_x * scale;
            float offset_y = (float)markup.move_y * scale;
            if (markup.is_new)
            {
                offset_x += (float)markup.x * scale;
                offset_y += (float)markup.y * scale;
            }
            ImVec2 min(corner_x + (float)markup.texture_area.x0 * factor,
                       corner_y + (float)markup.texture_area.y0 * factor);
            ImVec2 max(corner_x + (float)markup.texture_area.x1 * factor,
                       corner_y + (float)markup.texture_area.y1 * factor);
            // A scaled existing markup: its appearance stretched about its box's corner, as
            // viewers fit it to the new /Rect.
            float box_x = corner_x + (float)markup.x * scale;
            float box_y = corner_y + (float)markup.y * scale;
            float scale_x = (float)markup.scale_x;
            float scale_y = (float)markup.scale_y;
            min = { box_x + (min.x - box_x) * scale_x + offset_x,
                    box_y + (min.y - box_y) * scale_y + offset_y };
            max = { box_x + (max.x - box_x) * scale_x + offset_x,
                    box_y + (max.y - box_y) * scale_y + offset_y };
            draw->AddImage((ImTextureID)(intptr_t)markup.texture.view, min, max);
        }

        if (markup.selected || (int)i == hovered)
        {
            ImVec2 min;
            ImVec2 max;
            markup_screen_rect(tab, markup, min, max);
            min = { min.x - OUTLINE_GAP, min.y - OUTLINE_GAP };
            max = { max.x + OUTLINE_GAP, max.y + OUTLINE_GAP };
            if (markup.selected)
            {
                ImU32 color =
                    editor_markup_editable(tab, markup) ? SELECTED_COLOR : READ_ONLY_COLOR;
                draw->AddRect(min, max, color, 0.0f, 0, SELECTED_THICKNESS);
            }
            else
            {
                draw->AddRect(min, max, HOVER_COLOR);
            }
        }
    }
}

// Small squares on the selection's handles, and an outline around a selection of several.
static void draw_handles(DocumentTab& tab)
{
    std::vector<HandleSpot> spots;
    selection_handles(tab, spots);
    if (spots.empty())
    {
        return;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (spots.size() >= 4)
    {
        if (editor_selected_count(tab) > 1)
        {
            draw->AddRect(spots[0].position, spots[2].position, SELECTED_COLOR);
        }
    }
    float half = HANDLE_SIZE * (float)tab.viewer.dpi_scale / 2.0f;
    for (const HandleSpot& spot : spots)
    {
        ImVec2 min(spot.position.x - half, spot.position.y - half);
        ImVec2 max(spot.position.x + half, spot.position.y + half);
        draw->AddRectFilled(min, max, HANDLE_FILL);
        draw->AddRect(min, max, SELECTED_COLOR);
    }
}

// Right click on a page away from markups.
static void draw_page_menu(DocumentTab& tab)
{
    if (!ImGui::BeginPopup(PAGE_MENU))
    {
        return;
    }
    if (ImGui::MenuItem("Add Blank Page"))
    {
        editor_insert_blank_page(tab, tab.menu_page);
    }
    ImGui::SetItemTooltip("After this page, same size and orientation; saved with the file");
    ImGui::EndPopup();
}

static void draw_context_menu(DocumentTab& tab, Tools& tools)
{
    if (!ImGui::BeginPopup(CONTEXT_MENU))
    {
        return;
    }

    std::vector<Markup> usable;
    bool can_save_stamp = selection_as_markups(tab, tools.font, usable);
    if (ImGui::MenuItem("Save as stamp...", nullptr, false, can_save_stamp))
    {
        tools_save_as_stamp(tools, usable);
    }
    ImGui::SetItemTooltip("Text, lines and ink in the selection become a stamp");

    bool editable = any_selected_editable(tab);
    if (ImGui::MenuItem("Delete", "Del", false, editable))
    {
        editor_delete_selected(tab);
    }
    if (!editable)
    {
        ImGui::TextDisabled("Read-only: tick \"Edit existing\" in the toolbar");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Properties"))
    {
        editor_open_properties(tab, tools);
    }
    ImGui::EndPopup();
}

static void clear_selection(DocumentTab& tab)
{
    stop_dragging(tab);
    for (EditorMarkup& markup : tab.markups)
    {
        markup.selected = false;
    }
}

// Ends a move or resize of the selection, keeping what it has done so far.
static void stop_dragging(DocumentTab& tab)
{
    tab.drag_armed = false;
    tab.resize_handle = Handle::NONE;
    tab.resize_start.clear();
}

static bool any_selected_editable(const DocumentTab& tab)
{
    for (const EditorMarkup& markup : tab.markups)
    {
        if (markup.selected && !markup.deleted && editor_markup_editable(tab, markup))
        {
            return true;
        }
    }
    return false;
}

static std::string text_value(PdfDocument& document, const PdfObject& object, const char* key)
{
    const PdfObject* value = pdf_dictionary_get_resolved(document, object, key);
    return value->type == PdfType::STRING ? pdf_text_to_utf8(value->text) : "";
}

// A markup placed with a tool: on the tab until saved, selected so it can be moved right away.
static void add_new_markup(DocumentTab& tab, const Markup& markup)
{
    editor_record_change(tab);
    clear_selection(tab);
    EditorMarkup entry;
    entry.is_new = true;
    entry.markup = markup;
    entry.page_index = markup.page_index;
    entry.kind = markup_kind_name(markup.kind);
    entry.subject = markup.subject;
    entry.author = markup.author;
    std::string date;
    pdf_date_from_time(markup.created, date);
    entry.created = pdf_date_display(date);
    entry.modified = entry.created;
    entry.contents = markup.text;
    entry.x = markup.x;
    entry.y = markup.y;
    entry.width = markup.width;
    entry.height = markup.height;
    entry.selected = true;
    tab.markups.push_back(entry);
    tab.dirty = true;
}

static Markup new_markup(const Tools& tools, MarkupKind kind, const char* subject,
                         size_t page_index)
{
    Markup markup;
    markup.kind = kind;
    markup.page_index = page_index;
    markup.subject = subject;
    markup.author = tools.settings.author;
    markup.created = time(nullptr);
    markup.modified = markup.created;
    markup.color = tools.color;
    markup.font_size = tools.text_size;
    markup.line_width = tools.line_width;
    return markup;
}

// What a click or drag does with each tool other than Select.
static void handle_tool(DocumentTab& tab, Tools& tools, int hovered)
{
    (void)hovered;
    Viewer& viewer = tab.viewer;
    ImGuiIO& io = ImGui::GetIO();
    // The Text tool's own field may be active: a click elsewhere places it and starts another.
    bool typing_field_active = tab.typing && tools.tool == Tool::TEXT;
    bool in_pages =
        viewer_mouse_in_pages(viewer) && (!ImGui::IsAnyItemActive() || typing_field_active);
    size_t page = 0;
    double x = 0.0;
    double y = 0.0;
    bool on_page = viewer_point_on_page(viewer, io.MousePos.x, io.MousePos.y, page, x, y);
    bool clicked = in_pages && on_page && ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    switch (tools.tool)
    {
        case Tool::SELECT:
        case Tool::HAND: // the viewer pans
            return;

        case Tool::TEXT:
            if (clicked && !ImGui::IsAnyItemHovered())
            {
                finish_typing(tab, tools);
                tab.typing = true;
                tab.typing_focus = true;
                tab.typing_page = page;
                tab.typing_x = x;
                tab.typing_y = y;
                tab.typing_text[0] = '\0';
            }
            return;

        case Tool::DATE:
            if (clicked)
            {
                editor_place_date(tab, tools, page, x, y);
            }
            return;

        case Tool::SNAPSHOT:
            handle_snapshot_tool(tab, tools, clicked, page, x, y);
            return;

        case Tool::LINE:
        case Tool::PEN:
            if (clicked)
            {
                tab.drawing = true;
                tab.drawing_tool = tools.tool;
                tab.drawing_page = page;
                tab.drawing_points = { { x, y } };
                if (tools.tool == Tool::LINE)
                {
                    tab.drawing_points.push_back({ x, y });
                }
            }
            if (!tab.drawing)
            {
                return;
            }
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                // Points are kept relative to the page the stroke started on.
                float corner_x = 0.0f;
                float corner_y = 0.0f;
                viewer_page_corner(viewer, tab.drawing_page, corner_x, corner_y);
                double scale = viewer_pixels_per_point(viewer);
                Point here = { (io.MousePos.x - corner_x) / scale,
                               (io.MousePos.y - corner_y) / scale };
                if (tools.tool == Tool::LINE)
                {
                    tab.drawing_points[1] = here;
                }
                else
                {
                    Point last = tab.drawing_points.back();
                    double dx = here.x - last.x;
                    double dy = here.y - last.y;
                    if (dx * dx + dy * dy >= PEN_STEP * PEN_STEP)
                    {
                        tab.drawing_points.push_back(here);
                    }
                }
                return;
            }

            // Button released: the stroke becomes a markup, unless it is only a click.
            tab.drawing = false;
            {
                double length = 0.0;
                for (size_t i = 1; i < tab.drawing_points.size(); i++)
                {
                    Point a = tab.drawing_points[i - 1];
                    Point b = tab.drawing_points[i];
                    length += std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
                }
                if (tab.drawing_points.size() < 2 || length < MIN_LINE_LENGTH)
                {
                    return;
                }
            }
            {
                MarkupKind kind = tools.tool == Tool::LINE ? MarkupKind::LINE : MarkupKind::INK;
                Markup markup = new_markup(tools, kind, kind == MarkupKind::LINE ? "Line" : "Ink",
                                           tab.drawing_page);
                markup.strokes.push_back(tab.drawing_points);
                markup_fit_strokes(markup);
                add_new_markup(tab, markup);
            }
            return;

        case Tool::STAMP:
            if (clicked)
            {
                editor_place_stamp(tab, tools, tools.stamp_index, page, x, y);
            }
            return;
    }
}

// The text field of the Text tool, the stroke being drawn, the stamp under the mouse.
static void draw_tool_feedback(DocumentTab& tab, Tools& tools)
{
    Viewer& viewer = tab.viewer;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    float scale = (float)viewer_pixels_per_point(viewer);
    ImU32 color = ImGui::ColorConvertFloat4ToU32(
        ImVec4((float)tools.color.r, (float)tools.color.g, (float)tools.color.b, 1.0f));

    if (tab.typing && tools.tool == Tool::TEXT)
    {
        draw_typing_field(tab, tools, draw, scale);
    }

    if (tab.drawing && tab.drawing_tool == Tool::SNAPSHOT && tab.drawing_points.size() == 2)
    {
        float corner_x = 0.0f;
        float corner_y = 0.0f;
        viewer_page_corner(viewer, tab.drawing_page, corner_x, corner_y);
        Point a = tab.drawing_points[0];
        Point b = tab.drawing_points[1];
        draw->AddRect(ImVec2(corner_x + (float)std::fmin(a.x, b.x) * scale,
                             corner_y + (float)std::fmin(a.y, b.y) * scale),
                      ImVec2(corner_x + (float)std::fmax(a.x, b.x) * scale,
                             corner_y + (float)std::fmax(a.y, b.y) * scale),
                      SELECTED_COLOR, 0.0f, 0, SELECTED_THICKNESS);
    }
    else if (tab.drawing && tab.drawing_points.size() >= 2)
    {
        float corner_x = 0.0f;
        float corner_y = 0.0f;
        viewer_page_corner(viewer, tab.drawing_page, corner_x, corner_y);
        std::vector<ImVec2> points;
        for (const Point& p : tab.drawing_points)
        {
            points.push_back(ImVec2(corner_x + (float)p.x * scale, corner_y + (float)p.y * scale));
        }
        float thickness = (float)tools.line_width * scale;
        draw->AddPolyline(points.data(), (int)points.size(), color, ImDrawFlags_RoundCornersAll,
                          thickness > 1.0f ? thickness : 1.0f);
    }

    if (viewer_mouse_in_pages(viewer))
    {
        draw_date_ghost(tools, draw, scale);
    }

    // The stamp follows the mouse until it is placed.
    bool stamp_ready = tools.tool == Tool::STAMP && tools.stamp_index >= 0 &&
                       tools.stamp_index < (int)tools.previews.size() &&
                       tools.previews_scale > 0.0;
    if (stamp_ready && viewer_mouse_in_pages(viewer))
    {
        const Texture& preview = tools.previews[(size_t)tools.stamp_index];
        if (preview.view != nullptr)
        {
            float to_screen = scale / (float)tools.previews_scale;
            float width = (float)preview.width * to_screen;
            float height = (float)preview.height * to_screen;
            ImVec2 mouse = ImGui::GetIO().MousePos;
            draw->AddImage((ImTextureID)(intptr_t)preview.view,
                           ImVec2(mouse.x - width / 2.0f, mouse.y - height / 2.0f),
                           ImVec2(mouse.x + width / 2.0f, mouse.y + height / 2.0f), ImVec2(0, 0),
                           ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * GHOST_ALPHA)));
        }
    }
}

// The text being typed, drawn as it will be placed: the markups' font at the toolbar's size and
// colour, at the zoom, on the baseline the placed text will have; no field around it, only a
// thin outline of its box. Enter places it, Escape drops it.
static void draw_typing_field(DocumentTab& tab, Tools& tools, ImDrawList* draw, float scale)
{
    float corner_x = 0.0f;
    float corner_y = 0.0f;
    viewer_page_corner(tab.viewer, tab.typing_page, corner_x, corner_y);

    // The box the text will get, as editor_place_text lays it out.
    Markup box;
    box.kind = MarkupKind::TEXT;
    box.text = tab.typing_text[0] != '\0' ? tab.typing_text : TYPING_EMPTY_TEXT;
    box.font_size = tools.text_size;
    markup_fit_text(box, tools.font);
    float left = corner_x + (float)tab.typing_x * scale;
    float top = corner_y + (float)(tab.typing_y - box.height / 2.0) * scale;
    draw->AddRect(ImVec2(left, top),
                  ImVec2(left + (float)box.width * scale, top + (float)box.height * scale),
                  HOVER_COLOR);

    ImGuiStyle& style = ImGui::GetStyle();
    float ratio = typing_font_ratio(tools);
    float pixels = (float)tools.text_size * scale * (ratio > 0.0f ? ratio : 1.0f);
    ImFont* font = tools.typing_font != nullptr ? tools.typing_font : ImGui::GetFont();
    ImGui::PushFont(font, pixels / (style.FontScaleMain * style.FontScaleDpi));
    float ascent = ImGui::GetFontBaked()->Ascent;
    ImGui::SetCursorScreenPos(ImVec2(left + (float)markup_text_left(box) * scale,
                                     top + (float)markup_text_baseline(box) * scale - ascent));

    ImU32 color = ImGui::ColorConvertFloat4ToU32(
        ImVec4((float)tools.color.r, (float)tools.color.g, (float)tools.color.b, 1.0f));
    ImVec4 clear(0.0f, 0.0f, 0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, clear);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, color);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, clear); // the box outline is enough
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (tab.typing_focus)
    {
        ImGui::SetKeyboardFocusHere();
        tab.typing_focus = false;
    }
    // Wide enough for the text and the next letters, so it doesn't scroll sideways.
    float width = ImGui::CalcTextSize(tab.typing_text).x + pixels * TYPING_SPARE_EMS;
    ImGui::SetNextItemWidth(width);
    bool enter =
        ImGui::InputTextWithHint("##typing", "Type, then Enter", tab.typing_text,
                                 sizeof(tab.typing_text), ImGuiInputTextFlags_EnterReturnsTrue);
    bool escaped = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(6);
    ImGui::PopFont();

    if (enter)
    {
        finish_typing(tab, tools);
    }
    else if (escaped)
    {
        // Dropped, and back to Select like Escape with any other tool.
        tab.typing = false;
        tab.typing_text[0] = '\0';
        tools_select(tools, Tool::SELECT);
    }
}

// Dear ImGui's size for the typing font per point of PDF font size, measured once from the
// same text in both: ImGui sizes a font by its ascent plus descent, PDF by its em.
static float typing_font_ratio(Tools& tools)
{
    if (tools.typing_font_ratio > 0.0f || tools.typing_font == nullptr || !tools.font_loaded)
    {
        return tools.typing_font_ratio;
    }
    Markup sample;
    sample.kind = MarkupKind::TEXT;
    sample.text = TYPING_MEASURE_TEXT;
    sample.font_size = TYPING_MEASURE_SIZE;
    markup_fit_text(sample, tools.font);
    double pdf_width = sample.width - 2.0 * markup_text_left(sample);
    ImVec2 imgui_size =
        tools.typing_font->CalcTextSizeA(TYPING_MEASURE_SIZE, FLT_MAX, 0.0f, TYPING_MEASURE_TEXT);
    if (imgui_size.x > 0.0f && pdf_width > 0.0)
    {
        tools.typing_font_ratio = (float)(pdf_width / imgui_size.x);
    }
    return tools.typing_font_ratio;
}

// The Date tool's ghost: today's date where a click would put it.
static void draw_date_ghost(const Tools& tools, ImDrawList* draw, float scale)
{
    const Texture& preview = tools.date_preview;
    if (tools.tool != Tool::DATE || preview.view == nullptr || tools.date_preview_scale <= 0.0)
    {
        return;
    }
    float to_screen = scale / (float)tools.date_preview_scale;
    ImVec2 mouse = ImGui::GetIO().MousePos;
    ImVec2 min(mouse.x + tools.date_preview_x * to_screen,
               mouse.y + tools.date_preview_y * to_screen);
    ImVec2 max(min.x + (float)preview.width * to_screen,
               min.y + (float)preview.height * to_screen);
    draw->AddImage((ImTextureID)(intptr_t)preview.view, min, max, ImVec2(0, 0), ImVec2(1, 1),
                   IM_COL32(255, 255, 255, (int)(255 * GHOST_ALPHA)));
}

// The typed text becomes a markup (nothing if it is empty): its left edge at the click,
// vertically centred on it.
static void finish_typing(DocumentTab& tab, Tools& tools)
{
    if (!tab.typing)
    {
        return;
    }
    tab.typing = false;
    if (tab.typing_text[0] == '\0' || !tools.font_loaded)
    {
        return;
    }

    editor_place_text(tab, tools, tab.typing_page, tab.typing_x, tab.typing_y, tab.typing_text,
                      "Text");
    tab.typing_text[0] = '\0';
}

// The selection as markups for a stamp: new ones as they are, existing ones read back from
// the file (text, ink, lines; other kinds are skipped) with their unsaved scale. Returns false
// if nothing could be used.
static bool selection_as_markups(DocumentTab& tab, const PdfFont& font,
                                 std::vector<Markup>& markups)
{
    markups.clear();
    for (const EditorMarkup& entry : tab.markups)
    {
        if (!entry.selected || entry.deleted)
        {
            continue;
        }
        Markup markup;
        if (entry.is_new)
        {
            markup = entry.markup;
            markup.x = entry.x;
            markup.y = entry.y;
        }
        else if (entry.object == nullptr ||
                 !markup_from_annotation(tab.viewer.document, entry.page_index, *entry.object,
                                         markup))
        {
            continue;
        }
        else if (entry.scale_x != 1.0 || entry.scale_y != 1.0)
        {
            markup_scale(markup, font, entry.x, entry.y, entry.scale_x, entry.scale_y);
        }
        markup.x += entry.move_x;
        markup.y += entry.move_y;
        markups.push_back(markup);
    }
    return !markups.empty();
}

void editor_place_text(DocumentTab& tab, Tools& tools, size_t page, double x, double y,
                       const std::string& text, const char* subject)
{
    if (!usable_point(x, y))
    {
        return;
    }

    if (text.empty() || !tools.font_loaded || page >= tab.viewer.document.pages.size())
    {
        return;
    }
    Markup markup = new_markup(tools, MarkupKind::TEXT, subject, page);
    markup.text = text;
    markup_fit_text(markup, tools.font);
    markup.x = x;
    markup.y = y - markup.height / 2.0;
    add_new_markup(tab, markup);
}

void editor_place_date(DocumentTab& tab, Tools& tools, size_t page, double x, double y)
{
    editor_place_text(tab, tools, page, x, y, settings_format_date(tools.settings, time(nullptr)),
                      "Date");
}

void editor_place_line(DocumentTab& tab, Tools& tools, size_t page, double x0, double y0,
                       double x1, double y1)
{
    if (!usable_point(x0, y0) || !usable_point(x1, y1))
    {
        return;
    }

    if (page >= tab.viewer.document.pages.size())
    {
        return;
    }
    Markup markup = new_markup(tools, MarkupKind::LINE, "Line", page);
    markup.strokes.push_back({ { x0, y0 }, { x1, y1 } });
    markup_fit_strokes(markup);
    add_new_markup(tab, markup);
}

void editor_place_stamp(DocumentTab& tab, Tools& tools, int stamp_index, size_t page, double x,
                        double y)
{
    if (!usable_point(x, y))
    {
        return;
    }

    if (stamp_index < 0 || stamp_index >= (int)tools.stamps.size() || !tools.font_loaded ||
        page >= tab.viewer.document.pages.size())
    {
        return;
    }
    std::vector<Markup> placed;
    stamp_place(tools.stamps[(size_t)stamp_index], tools.settings, time(nullptr), page, x, y,
                tools.font, placed);
    // The stamp's markups are one step in the undo history.
    editor_record_change(tab);
    tab.recording_paused = true;
    std::vector<size_t> added;
    for (const Markup& markup : placed)
    {
        add_new_markup(tab, markup);
        added.push_back(tab.markups.size() - 1);
    }
    tab.recording_paused = false;
    log_info("placed stamp \"%s\" on page %zu", tools.stamps[(size_t)stamp_index].name.c_str(),
             page + 1);
    // The whole stamp stays selected, so it moves as one.
    for (size_t index : added)
    {
        tab.markups[index].selected = true;
    }
}

bool editor_save_selection_as_stamp(DocumentTab& tab, Tools& tools)
{
    std::vector<Markup> markups;
    if (!selection_as_markups(tab, tools.font, markups))
    {
        return false;
    }
    tools_save_as_stamp(tools, markups);
    return true;
}

void editor_finish_input(DocumentTab& tab, Tools& tools)
{
    finish_typing(tab, tools);
    tab.drawing = false;
    tab.drawing_points.clear();
}

static std::string file_name(const std::string& path)
{
    size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Keeps the first and last few characters (UTF-8 aware) of a long name, with "..." between.
static std::string shorten_name(const std::string& name)
{
    std::vector<size_t> starts; // byte offset of each character
    for (size_t i = 0; i < name.size(); i++)
    {
        if (((unsigned char)name[i] & UTF8_CONTINUATION_MASK) != UTF8_CONTINUATION)
        {
            starts.push_back(i);
        }
    }
    if (starts.size() <= SHORT_NAME_START + SHORT_NAME_END + 3)
    {
        return name;
    }
    return name.substr(0, starts[SHORT_NAME_START]) + "..." +
           name.substr(starts[starts.size() - SHORT_NAME_END]);
}

// Snapshot tool: drag a box on a page; on release, the page's content inside it (not its
// markups) becomes a new stamp, named in the "Save as stamp" dialog.
static void handle_snapshot_tool(DocumentTab& tab, Tools& tools, bool clicked, size_t page,
                                 double x, double y)
{
    if (clicked)
    {
        tab.drawing = true;
        tab.drawing_tool = Tool::SNAPSHOT;
        tab.drawing_page = page;
        tab.drawing_points = { { x, y }, { x, y } };
    }
    if (!tab.drawing)
    {
        return;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        double mouse_x = 0.0;
        double mouse_y = 0.0;
        mouse_on_page(tab, tab.drawing_page, mouse_x, mouse_y);
        tab.drawing_points[1] = { mouse_x, mouse_y };
        return;
    }

    // Released elsewhere (e.g. in another tab): the box is dropped, not taken later.
    tab.drawing = false;
    if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        return;
    }
    Point a = tab.drawing_points[0];
    Point b = tab.drawing_points[1];
    editor_snapshot(tab, tools, tab.drawing_page, std::fmin(a.x, b.x), std::fmin(a.y, b.y),
                    std::fabs(b.x - a.x), std::fabs(b.y - a.y));
}

static const char* markup_kind_name(MarkupKind kind)
{
    switch (kind)
    {
        case MarkupKind::TEXT:
            return "FreeText";
        case MarkupKind::INK:
            return "Ink";
        case MarkupKind::LINE:
            return "Line";
        case MarkupKind::SNAPSHOT:
            return "Stamp";
    }
    return "Ink";
}

bool editor_snapshot(DocumentTab& tab, Tools& tools, size_t page, double x, double y, double width,
                     double height)
{
    if (width < MIN_SNAPSHOT_SIZE || height < MIN_SNAPSHOT_SIZE)
    {
        return false;
    }
    Markup markup;
    markup.kind = MarkupKind::SNAPSHOT;
    markup.x = x;
    markup.y = y;
    markup.width = width;
    markup.height = height;
    if (!snapshot_capture(tab.viewer.document, page, x, y, width, height, markup.snapshot))
    {
        return false;
    }
    tools_save_as_stamp(tools, { markup });
    return true;
}

// A display point a markup can be placed at: finite and not absurdly far off the page.
static bool usable_point(double x, double y)
{
    return std::isfinite(x) && std::isfinite(y) && std::fabs(x) <= MAX_PLACE_COORDINATE &&
           std::fabs(y) <= MAX_PLACE_COORDINATE;
}

std::string editor_state_text(const DocumentTab& tab)
{
    std::string text;
    char line[1024];
    for (const EditorMarkup& m : tab.markups)
    {
        snprintf(line, sizeof(line),
                 "%d %d %d %d %zu %zu %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g "
                 "%.17g %.17g %.17g %.17g %.17g %zu %zu %s\n",
                 m.is_new, m.number, m.deleted, m.reshaped, m.page_index, m.markup.page_index, m.x,
                 m.y, m.width, m.height, m.move_x, m.move_y, m.scale_x, m.scale_y, m.markup.x,
                 m.markup.y, m.markup.width, m.markup.height, m.markup.font_size,
                 m.markup.strokes.size(), m.markup.snapshot.size(), m.contents.c_str());
        text += line;
    }
    const std::vector<PdfPage>& pages = tab.viewer.document.pages;
    snprintf(line, sizeof(line), "pages %zu dirty %d added", pages.size(), tab.dirty);
    text += line;
    for (size_t i = 0; i < pages.size(); i++)
    {
        if (pages[i].inserted)
        {
            snprintf(line, sizeof(line), " %zu", i);
            text += line;
        }
    }
    return text;
}

bool editor_test_spot(const DocumentTab& tab, int spot, float& x, float& y)
{
    if (spot >= 0)
    {
        std::vector<HandleSpot> spots;
        selection_handles(tab, spots);
        if ((size_t)spot >= spots.size())
        {
            return false;
        }
        x = spots[(size_t)spot].position.x;
        y = spots[(size_t)spot].position.y;
        return true;
    }
    for (const EditorMarkup& markup : tab.markups)
    {
        if (markup.selected && !markup.deleted &&
            viewer_page_visible(tab.viewer, markup.page_index))
        {
            ImVec2 min;
            ImVec2 max;
            markup_screen_rect(tab, markup, min, max);
            x = (min.x + max.x) / 2.0f;
            y = (min.y + max.y) / 2.0f;
            return true;
        }
    }
    return false;
}

// The tab's markups and added pages as they are now. Textures aren't copied: each belongs to
// one markup, and a restored markup draws itself again.
static void capture_state(const DocumentTab& tab, UndoState& state)
{
    state.markups = tab.markups;
    for (EditorMarkup& markup : state.markups)
    {
        markup.texture = Texture{};
        markup.texture_dpi = 0.0;
        markup.texture_failed = false;
    }
    state.pages.clear();
    const std::vector<PdfPage>& pages = tab.viewer.document.pages;
    for (size_t i = 0; i < pages.size(); i++)
    {
        if (pages[i].inserted)
        {
            state.pages.push_back({ .index = i, .page = pages[i] });
        }
    }
    state.dirty = tab.dirty;
}

// Whether two lists of the same markups have every markup where and as big as the other's.
static bool same_shapes(const std::vector<EditorMarkup>& a, const std::vector<EditorMarkup>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (size_t i = 0; i < a.size(); i++)
    {
        const EditorMarkup& p = a[i];
        const EditorMarkup& q = b[i];
        if (p.x != q.x || p.y != q.y || p.width != q.width || p.height != q.height ||
            p.move_x != q.move_x || p.move_y != q.move_y || p.scale_x != q.scale_x ||
            p.scale_y != q.scale_y || p.reshaped != q.reshaped || p.markup.x != q.markup.x ||
            p.markup.y != q.markup.y || p.markup.width != q.markup.width ||
            p.markup.height != q.markup.height || p.markup.font_size != q.markup.font_size ||
            p.markup.line_width != q.markup.line_width ||
            p.markup.strokes.size() != q.markup.strokes.size())
        {
            return false;
        }
        for (size_t s = 0; s < p.markup.strokes.size(); s++)
        {
            const std::vector<Point>& ps = p.markup.strokes[s];
            const std::vector<Point>& qs = q.markup.strokes[s];
            if (ps.size() != qs.size())
            {
                return false;
            }
            for (size_t k = 0; k < ps.size(); k++)
            {
                if (ps[k].x != qs[k].x || ps[k].y != qs[k].y)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// Puts the tab back as it was in state. Anything half done (a drag, a resize, a stroke, typing)
// is dropped first.
static void restore_state(DocumentTab& tab, const UndoState& state)
{
    stop_dragging(tab);
    tab.resize_handle = Handle::NONE;
    tab.resize_start.clear();
    tab.drawing = false;
    tab.drawing_points.clear();
    tab.typing = false;
    tab.typing_text[0] = '\0';

    free_markup_textures(tab);
    tab.markups = state.markups;

    // Blank pages: the file's own pages never change; the added ones go back where they were.
    std::vector<PdfPage>& pages = tab.viewer.document.pages;
    bool had_added = false;
    for (size_t i = pages.size(); i > 0; i--)
    {
        if (pages[i - 1].inserted)
        {
            pages.erase(pages.begin() + (ptrdiff_t)(i - 1));
            had_added = true;
        }
    }
    for (const UndoPage& added : state.pages)
    {
        size_t index = added.index < pages.size() ? added.index : pages.size();
        pages.insert(pages.begin() + (ptrdiff_t)index, added.page);
    }
    if (had_added || !state.pages.empty())
    {
        viewer_pages_changed(tab.viewer);
    }
    tab.dirty = state.dirty;
}
