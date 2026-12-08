#include "gui/editor.hpp"

#include "file.hpp"
#include "log.hpp"
#include "pdf/pdf_date.hpp"
#include "pdf/pdf_text.hpp"
#include "stamp/markup.hpp"

#include "imgui.h"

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
constexpr double PEN_STEP = 0.5;        // display points between recorded pen points
constexpr double MIN_LINE_LENGTH = 1.0; // display points
constexpr float TYPING_WIDTH = 260.0f;
constexpr float GHOST_ALPHA = 0.6f;
constexpr float PROPERTIES_WIDTH = 360.0f;
constexpr float PROPERTIES_MARGIN = 40.0f;

// Annotation kinds that aren't markups a user places: links, form fields, popup notes. They
// are still drawn (the page is rendered without annotations), but can't be selected.
constexpr const char* NOT_MARKUPS[] = { "Link", "Widget", "Popup" };

static void load_markups(DocumentTab& tab);
static void add_new_markup(DocumentTab& tab, const Markup& markup);
static void handle_tool(DocumentTab& tab, Tools& tools, int hovered);
static void draw_tool_feedback(DocumentTab& tab, Tools& tools);
static void finish_typing(DocumentTab& tab, Tools& tools);
static Markup new_markup(const Tools& tools, MarkupKind kind, const char* subject,
                         size_t page_index);
static bool selection_as_markups(DocumentTab& tab, std::vector<Markup>& markups);
static void free_markup_textures(DocumentTab& tab);
static void update_markup_texture(DocumentTab& tab, EditorMarkup& markup, Tools& tools,
                                  ID3D11Device* device, int& renders_left);
static void markup_screen_rect(const DocumentTab& tab, const EditorMarkup& markup, ImVec2& min,
                               ImVec2& max);
static int markup_under_mouse(const DocumentTab& tab);
static void handle_mouse(DocumentTab& tab, int hovered);
static void handle_keys(DocumentTab& tab);
static void draw_markups(DocumentTab& tab, Tools& tools, ID3D11Device* device, int hovered);
static void draw_context_menu(DocumentTab& tab, Tools& tools);
static void clear_selection(DocumentTab& tab);
static bool any_selected_editable(const DocumentTab& tab);
static std::string text_value(PdfDocument& document, const PdfObject& object, const char* key);

bool editor_open(DocumentTab& tab, const std::string& path)
{
    Viewer viewer;
    viewer.dpi_scale = tab.viewer.dpi_scale;
    if (!viewer_open(viewer, path))
    {
        return false;
    }

    editor_close(tab);
    tab.viewer = std::move(viewer);
    tab.dirty = false;
    tab.drag_armed = false;
    tab.typing = false;
    tab.typing_text[0] = '\0';
    tab.drawing = false;
    tab.drawing_points.clear();
    load_markups(tab);
    return true;
}

void editor_close(DocumentTab& tab)
{
    free_markup_textures(tab);
    tab.markups.clear();
    viewer_close(tab.viewer);
    tab.dirty = false;
    tab.drag_armed = false;
}

std::string editor_title(const DocumentTab& tab)
{
    const std::string& path = tab.viewer.path;
    size_t slash = path.find_last_of("\\/");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    return tab.dirty ? name + " *" : name;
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
    if (!viewer_begin(tab.viewer, device))
    {
        return;
    }

    int hovered = tools.tool == Tool::SELECT ? markup_under_mouse(tab) : -1;
    if (tools.tool == Tool::SELECT)
    {
        handle_mouse(tab, hovered);
    }
    else
    {
        handle_tool(tab, tools, hovered);
    }
    if (tools.tool != Tool::TEXT && tab.typing)
    {
        finish_typing(tab, tools);
    }
    if (tab.drawing && tools.tool != tab.drawing_tool)
    {
        tab.drawing = false;
        tab.drawing_points.clear();
    }
    handle_keys(tab);
    draw_markups(tab, tools, device, hovered);
    draw_tool_feedback(tab, tools);
    draw_context_menu(tab, tools);
    viewer_end(tab.viewer);
}

void editor_delete_selected(DocumentTab& tab)
{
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

bool editor_save(DocumentTab& tab, const std::string& path)
{
    std::vector<MarkupChange> changes;
    std::vector<Markup> added;
    time_t now = time(nullptr);
    for (const EditorMarkup& markup : tab.markups)
    {
        bool moved = markup.move_x != 0.0 || markup.move_y != 0.0;
        if (markup.is_new)
        {
            if (!markup.deleted)
            {
                Markup placed = markup.markup;
                placed.x = markup.x + markup.move_x;
                placed.y = markup.y + markup.move_y;
                if (moved)
                {
                    placed.modified = now;
                }
                added.push_back(placed);
            }
            continue;
        }
        if (markup.number <= 0 || (!markup.deleted && !moved))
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
        changes.push_back(change);
    }

    std::vector<uint8_t> out;
    if (changes.empty() && added.empty())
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

void editor_draw_properties(DocumentTab& tab)
{
    if (!tab.show_properties)
    {
        return;
    }

    // First shown at the right edge, out of the way of the pages' left side.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - PROPERTIES_WIDTH - PROPERTIES_MARGIN,
               viewport->WorkPos.y + viewport->WorkSize.y * 0.25f),
        ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(PROPERTIES_WIDTH, 0.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Properties", &tab.show_properties))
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
    else if (ImGui::BeginTable("properties", 2, ImGuiTableFlags_SizingStretchProp))
    {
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
        markup_draw(local, tools.font, viewer_pixels_per_point(viewer), bitmap, area);
    }
    else
    {
        pdf_render_annotation(viewer.document, viewer.cache, markup.page_index, *markup.object,
                              dpi, bitmap, area);
    }
    markup.texture_dpi = dpi;
    markup.texture_area = area;
    markup.texture_failed = bitmap.width == 0 || !texture_create(device, bitmap, markup.texture);
    if (markup.texture_failed)
    {
        texture_destroy(markup.texture);
    }
}

// The markup's box on screen, including any unsaved move.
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
    max = { min.x + (float)markup.width * scale, min.y + (float)markup.height * scale };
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

// Left click selects (Ctrl adds or removes), left drag moves editable selected markups, right
// click opens the context menu.
static void handle_mouse(DocumentTab& tab, int hovered)
{
    ImGuiIO& io = ImGui::GetIO();
    bool in_pages = viewer_mouse_in_pages(tab.viewer) && !ImGui::IsAnyItemActive();

    if (in_pages && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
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
            tab.drag_done_x = 0.0f;
            tab.drag_done_y = 0.0f;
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
            float factor = (float)(viewer_render_dpi(viewer) / markup.texture_dpi);
            float offset_x = (float)markup.move_x * scale;
            float offset_y = (float)markup.move_y * scale;
            if (markup.is_new)
            {
                offset_x += (float)markup.x * scale;
                offset_y += (float)markup.y * scale;
            }
            ImTextureID id = (ImTextureID)(intptr_t)markup.texture.view;
            draw->AddImage(id,
                           ImVec2(corner_x + (float)markup.texture_area.x0 * factor + offset_x,
                                  corner_y + (float)markup.texture_area.y0 * factor + offset_y),
                           ImVec2(corner_x + (float)markup.texture_area.x1 * factor + offset_x,
                                  corner_y + (float)markup.texture_area.y1 * factor + offset_y));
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

static void draw_context_menu(DocumentTab& tab, Tools& tools)
{
    if (!ImGui::BeginPopup(CONTEXT_MENU))
    {
        return;
    }

    std::vector<Markup> usable;
    bool can_save_stamp = selection_as_markups(tab, usable);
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
        ImGui::TextDisabled("Read-only: turn on \"Allow editing existing markups\"");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Properties"))
    {
        tab.show_properties = true;
    }
    ImGui::EndPopup();
}

static void clear_selection(DocumentTab& tab)
{
    for (EditorMarkup& markup : tab.markups)
    {
        markup.selected = false;
    }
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
    clear_selection(tab);
    EditorMarkup entry;
    entry.is_new = true;
    entry.markup = markup;
    entry.page_index = markup.page_index;
    entry.kind = markup.kind == MarkupKind::TEXT
                     ? "FreeText"
                     : (markup.kind == MarkupKind::LINE ? "Line" : "Ink");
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
        float corner_x = 0.0f;
        float corner_y = 0.0f;
        viewer_page_corner(viewer, tab.typing_page, corner_x, corner_y);
        float height = ImGui::GetFrameHeight();
        ImGui::SetCursorScreenPos(ImVec2(corner_x + (float)tab.typing_x * scale,
                                         corner_y + (float)tab.typing_y * scale - height / 2.0f));
        if (tab.typing_focus)
        {
            ImGui::SetKeyboardFocusHere();
            tab.typing_focus = false;
        }
        ImGui::SetNextItemWidth(TYPING_WIDTH * ImGui::GetStyle().FontScaleDpi);
        bool enter = ImGui::InputTextWithHint("##typing", "Type, then Enter", tab.typing_text,
                                              sizeof(tab.typing_text),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        if (enter)
        {
            finish_typing(tab, tools);
        }
        else if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            tab.typing = false;
            tab.typing_text[0] = '\0';
        }
    }

    if (tab.drawing && tab.drawing_points.size() >= 2)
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
// the file (text, ink, lines; other kinds are skipped). Returns false if nothing could be used.
static bool selection_as_markups(DocumentTab& tab, std::vector<Markup>& markups)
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
        markup.x += entry.move_x;
        markup.y += entry.move_y;
        markups.push_back(markup);
    }
    return !markups.empty();
}

void editor_place_text(DocumentTab& tab, Tools& tools, size_t page, double x, double y,
                       const std::string& text, const char* subject)
{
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
    if (stamp_index < 0 || stamp_index >= (int)tools.stamps.size() || !tools.font_loaded ||
        page >= tab.viewer.document.pages.size())
    {
        return;
    }
    std::vector<Markup> placed;
    stamp_place(tools.stamps[(size_t)stamp_index], tools.settings, time(nullptr), page, x, y,
                tools.font, placed);
    std::vector<size_t> added;
    for (const Markup& markup : placed)
    {
        add_new_markup(tab, markup);
        added.push_back(tab.markups.size() - 1);
    }
    // The whole stamp stays selected, so it moves as one.
    for (size_t index : added)
    {
        tab.markups[index].selected = true;
    }
}

bool editor_save_selection_as_stamp(DocumentTab& tab, Tools& tools)
{
    std::vector<Markup> markups;
    if (!selection_as_markups(tab, markups))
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
