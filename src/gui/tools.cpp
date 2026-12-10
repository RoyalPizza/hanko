#include "gui/tools.hpp"

#include "gui/icons.hpp"
#include "gui/theme.hpp"
#include "log.hpp"

#include "imgui.h"
#include "imgui_internal.h" // a custom drop area (ImRect)

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

// The sample's markup blue (#0255D6).
constexpr Color DEFAULT_COLOR = { 2.0 / 255.0, 85.0 / 255.0, 214.0 / 255.0 };
constexpr int STAMP_KEYS = 9;
constexpr const char* COLOR_POPUP = "colours";

// The colours new markups can have. Blue first: the markup blue of the sample.
struct BasicColor
{
    const char* name;
    Color color;
};
constexpr BasicColor BASIC_COLORS[] = {
    { "Blue", DEFAULT_COLOR },
    { "Black", { 0.0, 0.0, 0.0 } },
    { "Red", { 211.0 / 255.0, 47.0 / 255.0, 47.0 / 255.0 } },
    { "Green", { 46.0 / 255.0, 125.0 / 255.0, 50.0 / 255.0 } },
    { "Orange", { 239.0 / 255.0, 108.0 / 255.0, 0.0 } },
    { "Purple", { 123.0 / 255.0, 31.0 / 255.0, 162.0 / 255.0 } },
    { "Teal", { 0.0, 131.0 / 255.0, 143.0 / 255.0 } },
    { "Grey", { 117.0 / 255.0, 117.0 / 255.0, 117.0 / 255.0 } },
};
constexpr int BASIC_COLOR_COUNT = (int)(sizeof(BASIC_COLORS) / sizeof(BASIC_COLORS[0]));
constexpr float PREVIEW_POINTS_SCALE = 1.5f; // preview pixels per point, before monitor scale
constexpr float PREVIEW_MAX_WIDTH = 190.0f;
constexpr float PREVIEW_MAX_HEIGHT = 80.0f;
constexpr float SIZE_FIELD_WIDTH = 70.0f;
constexpr double MIN_TEXT_SIZE = 4.0;
constexpr double MAX_TEXT_SIZE = 96.0;
constexpr double MIN_LINE_WIDTH = 0.25;
constexpr double MAX_LINE_WIDTH = 12.0;
constexpr const char* STAMP_DRAG = "stamp";
constexpr float DROP_LINE_WIDTH = 2.0f; // where a dragged stamp will go, at 100%
// Preview concepts (Tools::preview_style).
constexpr int PREVIEW_HALO = 1;
constexpr int PREVIEW_LIGHTER = 2;
constexpr int PREVIEW_CREAM = 3;
constexpr int PREVIEW_GREY = 4;
constexpr double HALO_RADIUS = 1.5; // points around the ink
constexpr uint8_t HALO_RGB[3] = { 232, 236, 245 };
constexpr double LIGHTEN = 0.55;     // of the way to white
constexpr float CARD_PADDING = 4.0f; // pixels around a preview on its card, at 100%
constexpr ImU32 CARD_CREAM = IM_COL32(236, 228, 210, 255);
constexpr ImU32 CARD_GREY = IM_COL32(196, 201, 214, 255);
constexpr float DRAG_SCROLL_ZONE = 48.0f;   // pixels at the panel's top and bottom, at 100%
constexpr float DRAG_SCROLL_SPEED = 900.0f; // pixels a second at the very edge, at 100%
constexpr const char* SETTINGS_TITLE = "Settings";
constexpr const char* NAME_TITLE = "Save as stamp";
constexpr const char* RENAME_TITLE = "Rename stamp";
constexpr const char* STAMP_PROPERTIES_TITLE = "Stamp properties";
constexpr const char* EXPORT_TITLE = "Export stamps";
constexpr const char* IMPORT_TITLE = "Import stamps";
constexpr float STAMP_LIST_WIDTH = 520.0f; // the list in Export and Import, at 100%
constexpr float STAMP_LIST_HEIGHT = 260.0f;
constexpr const char* CLASH_NAMES[] = { "Replace", "Keep both", "Skip" };
constexpr double POINTS_PER_MM = 72.0 / 25.4;
constexpr const char* DELETE_TITLE = "Delete stamp";
constexpr const char* STAMPS_LABEL = "Stamps";
constexpr const char* STAMPS_HELP =
    "Keys 1-9 pick the first nine. Drag to reorder, right click to rename.";
constexpr const char* SIGNATURE_TITLE = "New signature";
constexpr const char* SIGNATURE_DEFAULT_NAME = "Signature";
constexpr float SIGNATURE_WIDTH = 240.0f; // the pad, in points (about 3.3 x 1.1 inches)
constexpr float SIGNATURE_HEIGHT = 80.0f;
constexpr float SIGNATURE_PIXELS_PER_POINT = 2.0f; // before monitor scale
constexpr float SIGNATURE_LINE_Y = 0.75f;          // the line to sign on, as part of the height
constexpr float SIGNATURE_MARGIN = 12.0f;          // points between the pad's edge and its line
constexpr double SIGNATURE_STEP = 0.5;             // points between recorded pen points
constexpr ImU32 SIGNATURE_PAPER = IM_COL32(255, 255, 255, 255);
constexpr ImU32 SIGNATURE_GUIDE = IM_COL32(170, 170, 170, 255);

struct ToolButton
{
    const char* label;
    const char* tooltip;
    Tool tool;
};

constexpr ToolButton TOOL_BUTTONS[] = {
    { ICON_SELECT, "Select and move markups", Tool::SELECT },
    { ICON_HAND, "Hand: drag to pan", Tool::HAND },
    { ICON_TEXT, "Text: click on the page and type, Enter to finish", Tool::TEXT },
    { ICON_DATE, "Date: click to place today's date", Tool::DATE },
    { ICON_LINE, "Line: drag for a straight line", Tool::LINE },
    { ICON_PEN, "Pen: drag to draw freehand", Tool::PEN },
    { ICON_SNAPSHOT, "Snapshot: drag a box to copy that part of the page as a new stamp",
      Tool::SNAPSHOT },
};

constexpr int TOOL_BUTTON_COUNT = (int)(sizeof(TOOL_BUTTONS) / sizeof(TOOL_BUTTONS[0]));
static_assert(TOOL_BUTTON_COUNT == THEME_TOOL_COLORS, "a theme colour for every tool");

static void rebuild_previews(Tools& tools, ID3D11Device* device, double scale);
static void add_halo(Bitmap& bitmap, int radius);
static void lighten(Bitmap& bitmap);
static void update_date_preview(Tools& tools, ID3D11Device* device, double scale);
static void scroll_while_dragging(Tools& tools);
static void draw_collapsed_panel(Tools& tools);
static void set_panel_collapsed(Tools& tools, bool collapsed);
static bool panel_button(const char* icon, const char* tooltip);
static bool draw_replace_note(const Tools& tools, const char* name);
static void draw_stamp_properties(Tools& tools);
static void draw_export_dialog(Tools& tools);
static void draw_import_dialog(Tools& tools);
static void import_chosen(Tools& tools);
static std::string stamp_contents(const Stamp& stamp);
static void draw_signature_dialog(Tools& tools);
static void draw_signature_pad(Tools& tools);
static void copy_text(char* buffer, size_t size, const std::string& text);

void tools_init(Tools& tools)
{
    tools.color = DEFAULT_COLOR;
    settings_load(settings_path(), tools.settings);
    if (!stamps_load(stamps_path(), tools.stamps))
    {
        stamps_default(tools.stamps);
    }
    tools.font_loaded = markup_load_font(tools.font_files, tools.font);
    if (!tools.font_loaded)
    {
        log_error("can't load the text font (Arial); text markups won't preview");
    }
    tools.stamps_changed = false;
}

void tools_shutdown(Tools& tools)
{
    for (Texture& preview : tools.previews)
    {
        texture_destroy(preview);
    }
    tools.previews.clear();
    texture_destroy(tools.date_preview);
    tools.date_preview_key.clear();
}

void tools_select(Tools& tools, Tool tool)
{
    tools.tool = tool;
    if (tool != Tool::STAMP)
    {
        tools.stamp_index = -1;
    }
}

void tools_select_stamp(Tools& tools, int index)
{
    if (index < 0 || index >= (int)tools.stamps.size())
    {
        return;
    }
    tools.tool = Tool::STAMP;
    tools.stamp_index = index;
}

void tools_draw_toolbar(Tools& tools)
{
    const ThemeColors& theme = theme_colors();
    for (int i = 0; i < TOOL_BUTTON_COUNT; i++)
    {
        const ToolButton& button = TOOL_BUTTONS[i];
        bool active = tools.tool == button.tool;
        int pushed = 0;
        if (theme.colorful_tools)
        {
            // Each tool its own colour: the icon, or the whole button when it is active.
            ImU32 color = theme.tool_colors[i];
            if (active)
            {
                ImGui::PushStyleColor(ImGuiCol_Button, color);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color);
                ImGui::PushStyleColor(ImGuiCol_Text, theme.tool_active_text);
                pushed = 3;
            }
            else
            {
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                pushed = 1;
            }
        }
        else if (active)
        {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            pushed = 1;
        }
        if (ImGui::Button(button.label))
        {
            tools_select(tools, button.tool);
        }
        ImGui::PopStyleColor(pushed);
        ImGui::SetItemTooltip("%s", button.tooltip);
        if (i + 1 < TOOL_BUTTON_COUNT)
        {
            ImGui::SameLine();
        }
    }
}

void tools_draw_options(Tools& tools)
{
    // The colour: a swatch that opens a row of basic colours.
    ImVec4 current((float)tools.color.r, (float)tools.color.g, (float)tools.color.b, 1.0f);
    float swatch = ImGui::GetFrameHeight();
    if (ImGui::ColorButton("##color", current, ImGuiColorEditFlags_NoTooltip,
                           ImVec2(swatch, swatch)) ||
        tools.open_colors)
    {
        ImGui::OpenPopup(COLOR_POPUP);
        tools.open_colors = false;
    }
    ImGui::SetItemTooltip("Colour of new markups");
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y),
                            ImGuiCond_Appearing);
    if (ImGui::BeginPopup(COLOR_POPUP))
    {
        for (int i = 0; i < BASIC_COLOR_COUNT; i++)
        {
            const BasicColor& basic = BASIC_COLORS[i];
            ImVec4 value((float)basic.color.r, (float)basic.color.g, (float)basic.color.b, 1.0f);
            if (i > 0)
            {
                ImGui::SameLine();
            }
            ImGui::PushID(i);
            if (ImGui::ColorButton(basic.name, value, ImGuiColorEditFlags_NoTooltip,
                                   ImVec2(swatch, swatch)))
            {
                tools.color = basic.color;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SetItemTooltip("%s", basic.name);
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    float scale = ImGui::GetStyle().FontScaleDpi;
    float text_size = (float)tools.text_size;
    ImGui::SetNextItemWidth(SIZE_FIELD_WIDTH * scale);
    if (ImGui::DragFloat("##text size", &text_size, 0.25f, (float)MIN_TEXT_SIZE,
                         (float)MAX_TEXT_SIZE, "%.1f pt"))
    {
        tools.text_size = text_size;
    }
    ImGui::SetItemTooltip("Text size");
    ImGui::SameLine();
    float line_width = (float)tools.line_width;
    ImGui::SetNextItemWidth(SIZE_FIELD_WIDTH * scale);
    if (ImGui::DragFloat("##line width", &line_width, 0.05f, (float)MIN_LINE_WIDTH,
                         (float)MAX_LINE_WIDTH, "%.2f pt"))
    {
        tools.line_width = line_width;
    }
    ImGui::SetItemTooltip("Line width for Line and Pen");
}

void tools_handle_keys(Tools& tools)
{
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeyAlt ||
        ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
    {
        return;
    }
    for (int i = 0; i < STAMP_KEYS; i++)
    {
        if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + i), false) ||
            ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_Keypad1 + i), false))
        {
            tools_select_stamp(tools, i);
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        tools_select(tools, Tool::SELECT);
    }
}

void tools_draw_stamps_panel(Tools& tools, ID3D11Device* device, double dpi_scale)
{
    if (tools.stamps_changed)
    {
        if (stamps_save(stamps_path(), tools.stamps))
        {
            log_info("saved %zu stamps to %s", tools.stamps.size(), stamps_path().c_str());
        }
        tools.stamps_changed = false;
        tools.previews_scale = 0.0; // rebuild
    }
    double scale = PREVIEW_POINTS_SCALE * dpi_scale;
    if (tools.previews_scale != scale || tools.previews.size() != tools.stamps.size())
    {
        rebuild_previews(tools, device, scale);
    }
    update_date_preview(tools, device, scale);
    if (tools.settings.stamps_panel_collapsed)
    {
        draw_collapsed_panel(tools);
        return;
    }

    ImGui::AlignTextToFramePadding(); // in line with the fold button
    ImGui::TextUnformatted(ICON_STAMP "  Stamps");
    if (theme_colors().flat_toolbar)
    {
        ImGui::SetItemTooltip("%s", STAMPS_HELP);
    }
    float button_size = ImGui::GetFrameHeight();
    ImGui::SameLine(ImGui::GetContentRegionMax().x - button_size);
    if (panel_button(ICON_COLLAPSE, "Hide the stamps panel"))
    {
        set_panel_collapsed(tools, true);
    }
    if (!theme_colors().flat_toolbar)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", STAMPS_HELP);
        ImGui::PopStyleColor();
    }
    if (ImGui::Button(ICON_SIGNATURE "  New signature..."))
    {
        tools_new_signature(tools);
    }
    ImGui::SetItemTooltip("Sign with the mouse or a pen; it becomes a stamp");
    ImGui::Separator();

    int move_from = -1;
    int move_to = -1;
    for (size_t i = 0; i < tools.stamps.size(); i++)
    {
        ImGui::PushID((int)i);
        bool selected = tools.tool == Tool::STAMP && tools.stamp_index == (int)i;
        char label[MAX_STAMP_NAME + 16];
        if (i < (size_t)STAMP_KEYS)
        {
            snprintf(label, sizeof(label), "%zu  %s", i + 1, tools.stamps[i].name.c_str());
        }
        else
        {
            snprintf(label, sizeof(label), "    %s", tools.stamps[i].name.c_str());
        }

        // The preview's size, fitted into the panel.
        const Texture& preview = tools.previews[i];
        ImVec2 preview_size(0.0f, 0.0f);
        if (preview.view != nullptr)
        {
            float width = (float)preview.width;
            float height = (float)preview.height;
            float fit = 1.0f;
            float max_width = PREVIEW_MAX_WIDTH * (float)dpi_scale;
            float max_height = PREVIEW_MAX_HEIGHT * (float)dpi_scale;
            if (width > max_width)
            {
                fit = max_width / width;
            }
            if (height * fit > max_height)
            {
                fit = max_height / height;
            }
            preview_size = ImVec2(width * fit, height * fit);
        }

        // One selectable covers the name and the preview under it, so the whole entry is
        // highlighted and clickable; the preview is drawn over it.
        ImGui::BeginGroup();
        ImVec2 top = ImGui::GetCursorScreenPos();
        float name_height = ImGui::GetTextLineHeightWithSpacing();
        float entry_height = name_height + preview_size.y;
        if (ImGui::Selectable(label, selected, 0, ImVec2(0.0f, entry_height)))
        {
            tools_select_stamp(tools, (int)i);
        }
        if (preview.view != nullptr)
        {
            ImGui::SetCursorScreenPos(ImVec2(top.x, top.y + name_height));
            if (tools.preview_style == PREVIEW_CREAM || tools.preview_style == PREVIEW_GREY)
            {
                // A card behind the preview, a little bigger than it.
                float pad = CARD_PADDING * (float)dpi_scale;
                ImVec2 min(top.x + pad, top.y + name_height);
                ImVec2 max(top.x + preview_size.x + pad * 3.0f,
                           top.y + name_height + preview_size.y + pad * 2.0f);
                ImGui::GetWindowDrawList()->AddRectFilled(
                    min, max, tools.preview_style == PREVIEW_CREAM ? CARD_CREAM : CARD_GREY,
                    ImGui::GetStyle().FrameRounding);
                ImGui::SetCursorScreenPos(ImVec2(top.x + pad * 2.0f, top.y + name_height + pad));
            }
            ImGui::Image((ImTextureID)(intptr_t)preview.view, preview_size);
        }
        ImGui::EndGroup();

        if (ImGui::BeginDragDropSource())
        {
            int index = (int)i;
            ImGui::SetDragDropPayload(STAMP_DRAG, &index, sizeof(index));
            ImGui::TextUnformatted(tools.stamps[i].name.c_str());
            ImGui::EndDragDropSource();
        }
        // Dropping goes above or below this stamp, by which half the mouse is over; a line
        // shows where while dragging. The drop area covers half the gap to each neighbour, so
        // no spot in the list is dead.
        ImVec2 entry_min = ImGui::GetItemRectMin();
        ImVec2 entry_max = ImGui::GetItemRectMax();
        float half_gap = ImGui::GetStyle().ItemSpacing.y;
        ImRect drop_area(ImVec2(entry_min.x, entry_min.y - half_gap),
                         ImVec2(entry_max.x, entry_max.y + half_gap));
        if (ImGui::BeginDragDropTargetCustom(drop_area, ImGui::GetID("drop")))
        {
            const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(
                STAMP_DRAG, ImGuiDragDropFlags_AcceptBeforeDelivery |
                                ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
            if (payload != nullptr && payload->DataSize == sizeof(int))
            {
                ImVec2 min = entry_min;
                ImVec2 max = entry_max;
                bool below = ImGui::GetIO().MousePos.y > (min.y + max.y) / 2.0f;
                float y = below ? max.y + half_gap : min.y - half_gap / 2.0f;
                ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x, y),
                                                    ImVec2(ImGui::GetWindowPos().x +
                                                               ImGui::GetWindowWidth() -
                                                               ImGui::GetStyle().WindowPadding.x,
                                                           y),
                                                    ImGui::GetColorU32(ImGuiCol_DragDropTarget),
                                                    DROP_LINE_WIDTH * (float)dpi_scale);
                if (payload->IsDelivery())
                {
                    memcpy(&move_from, payload->Data, sizeof(int));
                    move_to = (int)i + (below ? 1 : 0);
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopupContextItem("stamp menu"))
        {
            if (ImGui::MenuItem("Properties..."))
            {
                tools_stamp_properties(tools, (int)i);
            }
            if (ImGui::MenuItem("Rename..."))
            {
                tools.rename_index = (int)i;
                copy_text(tools.rename_buffer, sizeof(tools.rename_buffer), tools.stamps[i].name);
            }
            if (ImGui::MenuItem("Delete..."))
            {
                tools.delete_index = (int)i;
            }
            ImGui::EndPopup();
        }
        ImGui::Spacing();
        ImGui::PopID();
    }

    scroll_while_dragging(tools);

    // Changes after the loop, so the list isn't edited while it is drawn. move_to is the slot
    // between stamps (0 = above the first); taking the stamp out first shifts the later ones.
    int count = (int)tools.stamps.size();
    int slot = move_to > move_from ? move_to - 1 : move_to;
    if (move_from >= 0 && move_from < count && move_to >= 0 && move_to <= count &&
        slot != move_from)
    {
        Stamp moved = tools.stamps[(size_t)move_from];
        tools.stamps.erase(tools.stamps.begin() + move_from);
        tools.stamps.insert(tools.stamps.begin() + slot, moved);
        tools.stamps_changed = true;
        tools_select(tools, Tool::SELECT);
    }
}

void tools_begin_export(Tools& tools)
{
    tools.export_choice.assign(tools.stamps.size(), 1);
    tools.show_export = true;
}

void tools_export_choice(const Tools& tools, std::vector<Stamp>& stamps)
{
    stamps.clear();
    for (size_t i = 0; i < tools.stamps.size() && i < tools.export_choice.size(); i++)
    {
        if (tools.export_choice[i] != 0)
        {
            stamps.push_back(tools.stamps[i]);
        }
    }
}

void tools_begin_import(Tools& tools, const std::string& path, const std::vector<Stamp>& stamps)
{
    tools.import_path = path;
    tools.import_stamps = stamps;
    tools.import_choice.assign(stamps.size(), 1);
    tools.import_clash.assign(stamps.size(), ImportClash::REPLACE);
    tools.show_import = true;
}

void tools_stamp_properties(Tools& tools, int index)
{
    if (index < 0 || index >= (int)tools.stamps.size())
    {
        return;
    }
    const Stamp& stamp = tools.stamps[(size_t)index];
    tools.properties_index = index;
    tools.open_stamp_properties = true;
    copy_text(tools.properties_name, sizeof(tools.properties_name), stamp.name);
    copy_text(tools.properties_author, sizeof(tools.properties_author), stamp.author);
}

bool tools_stamps_panel_collapsed(const Tools& tools)
{
    return tools.settings.stamps_panel_collapsed;
}

void tools_new_signature(Tools& tools)
{
    tools.show_signature = true;
    tools.signing = false;
    tools.signature_strokes.clear();
    copy_text(tools.signature_name, sizeof(tools.signature_name), SIGNATURE_DEFAULT_NAME);
}

void tools_save_as_stamp(Tools& tools, const std::vector<Markup>& markups)
{
    if (markups.empty())
    {
        return;
    }
    tools.stamp_source = markups;
    tools.naming_stamp = true;
    copy_text(tools.stamp_name, sizeof(tools.stamp_name), "");
}

void tools_draw_dialogs(Tools& tools)
{
    // Save as stamp: ask for the name.
    if (tools.naming_stamp)
    {
        ImGui::OpenPopup(NAME_TITLE);
        tools.naming_stamp = false;
    }
    if (ImGui::BeginPopupModal(NAME_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        bool snapshot =
            tools.stamp_source.size() == 1 && tools.stamp_source[0].kind == MarkupKind::SNAPSHOT;
        if (snapshot)
        {
            ImGui::TextUnformatted("A snapshot of part of the page.");
        }
        else
        {
            // Only said when it happens: text with today's date in it.
            std::string today = settings_format_date(tools.settings, time(nullptr));
            bool dated = false;
            for (const Markup& markup : tools.stamp_source)
            {
                dated = dated || (markup.kind == MarkupKind::TEXT && !today.empty() &&
                                  markup.text.find(today) != std::string::npos);
            }
            if (dated)
            {
                ImGui::TextUnformatted("Today's date in the text becomes the date of the day "
                                       "it is placed.");
            }
        }
        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        bool enter = ImGui::InputText("Name", tools.stamp_name, sizeof(tools.stamp_name),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        bool named = tools.stamp_name[0] != '\0';
        bool replacing = draw_replace_note(tools, tools.stamp_name);
        ImGui::BeginDisabled(!named);
        bool save = ImGui::Button(replacing ? "Replace" : "Save") || (enter && named);
        ImGui::EndDisabled();
        if (save)
        {
            Stamp stamp;
            stamp_from_markups(tools.stamp_name, tools.stamp_source, tools.settings, time(nullptr),
                               stamp);
            stamps_put(tools.stamps, stamp);
            tools.stamps_changed = true;
            tools.stamp_source.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            tools.stamp_source.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    draw_signature_dialog(tools);
    draw_stamp_properties(tools);
    draw_export_dialog(tools);
    draw_import_dialog(tools);

    // Rename a stamp.
    if (tools.rename_index >= 0)
    {
        ImGui::OpenPopup(RENAME_TITLE);
    }
    if (ImGui::BeginPopupModal(RENAME_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        bool enter = ImGui::InputText("Name", tools.rename_buffer, sizeof(tools.rename_buffer),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        if ((ImGui::Button("OK") || enter) && tools.rename_buffer[0] != '\0' &&
            tools.rename_index >= 0 && tools.rename_index < (int)tools.stamps.size())
        {
            tools.stamps[(size_t)tools.rename_index].name = tools.rename_buffer;
            tools.stamps_changed = true;
            tools.rename_index = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            tools.rename_index = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Delete a stamp: it is gone from the stamps file, so ask first.
    if (tools.delete_index >= 0 && !ImGui::IsPopupOpen(DELETE_TITLE))
    {
        ImGui::OpenPopup(DELETE_TITLE);
    }
    if (ImGui::BeginPopupModal(DELETE_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        bool valid = tools.delete_index >= 0 && tools.delete_index < (int)tools.stamps.size();
        ImGui::Text("Delete the stamp \"%s\"?",
                    valid ? tools.stamps[(size_t)tools.delete_index].name.c_str() : "");
        if (ImGui::Button("Delete") && valid)
        {
            tools.stamps.erase(tools.stamps.begin() + tools.delete_index);
            tools.stamps_changed = true;
            tools_select(tools, Tool::SELECT);
            tools.delete_index = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape) || !valid)
        {
            tools.delete_index = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Settings.
    if (tools.show_settings)
    {
        copy_text(tools.author, sizeof(tools.author), tools.settings.author);
        copy_text(tools.date_format, sizeof(tools.date_format), tools.settings.date_format);
        tools.settings_theme = (int)theme_current();
        tools.theme_before = tools.settings_theme;
        ImGui::OpenPopup(SETTINGS_TITLE);
        tools.show_settings = false;
    }
    if (ImGui::BeginPopupModal(SETTINGS_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Author", tools.author, sizeof(tools.author));
        ImGui::SetItemTooltip("Written as the author of every markup you place");
        ImGui::InputText("Date format", tools.date_format, sizeof(tools.date_format));
        ImGui::SetItemTooltip("YYYY, YY, MM, M, DD, D; anything else is kept as is");
        Settings preview = tools.settings;
        preview.date_format = tools.date_format;
        ImGui::TextDisabled("Today: %s", settings_format_date(preview, time(nullptr)).c_str());
        // Picking a theme shows it right away; Cancel goes back.
        if (ImGui::BeginCombo("Theme", theme_name((Theme)tools.settings_theme)))
        {
            for (int i = 0; i < THEME_COUNT; i++)
            {
                if (ImGui::Selectable(theme_name((Theme)i), i == tools.settings_theme))
                {
                    tools.settings_theme = i;
                    tools.theme_request = i;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Saved in %s", settings_path().c_str());
        if (ImGui::Button("Save"))
        {
            tools.settings.author = tools.author;
            tools.settings.date_format = tools.date_format;
            tools.settings.theme = theme_key((Theme)tools.settings_theme);
            settings_save(settings_path(), tools.settings);
            log_info("settings saved: author \"%s\", date format %s, theme %s",
                     tools.settings.author.c_str(), tools.settings.date_format.c_str(),
                     tools.settings.theme.c_str());
            tools.previews_scale = 0.0; // dates in previews
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            tools.theme_request = tools.theme_before;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

static void rebuild_previews(Tools& tools, ID3D11Device* device, double scale)
{
    tools_shutdown(tools);
    tools.previews.resize(tools.stamps.size());
    for (size_t i = 0; i < tools.stamps.size(); i++)
    {
        if (!tools.font_loaded)
        {
            continue;
        }
        Bitmap bitmap;
        stamp_draw(tools.stamps[i], tools.settings, tools.font, scale, bitmap);
        if (tools.preview_style == PREVIEW_HALO)
        {
            add_halo(bitmap, (int)(HALO_RADIUS * scale + 0.5));
        }
        else if (tools.preview_style == PREVIEW_LIGHTER)
        {
            lighten(bitmap);
        }
        texture_create(device, bitmap, tools.previews[i]);
    }
    tools.previews_scale = scale;
}

// While a stamp is dragged to reorder, holding it near the top or bottom of the panel (or past
// it) scrolls the list that way, faster closer to the edge, so far-off places can be reached.
static void scroll_while_dragging(Tools& tools)
{
    tools.drag_scrolling = false;
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    if (payload == nullptr || !payload->IsDataType(STAMP_DRAG))
    {
        return;
    }
    ImVec2 mouse = ImGui::GetIO().MousePos;
    ImVec2 corner = ImGui::GetWindowPos();
    ImVec2 size = ImGui::GetWindowSize();
    if (mouse.x < corner.x || mouse.x > corner.x + size.x)
    {
        return;
    }
    float zone = DRAG_SCROLL_ZONE * ImGui::GetStyle().FontScaleDpi;
    float top_depth = corner.y + zone - mouse.y;               // > 0 inside the top zone
    float bottom_depth = mouse.y - (corner.y + size.y - zone); // > 0 inside the bottom zone
    float direction = 0.0f;
    float depth = 0.0f;
    if (top_depth > 0.0f && ImGui::GetScrollY() > 0.0f)
    {
        direction = -1.0f;
        depth = top_depth;
    }
    else if (bottom_depth > 0.0f && ImGui::GetScrollY() < ImGui::GetScrollMaxY())
    {
        direction = 1.0f;
        depth = bottom_depth;
    }
    if (direction == 0.0f)
    {
        return;
    }
    float closeness = depth / zone > 1.0f ? 1.0f : depth / zone;
    float speed = DRAG_SCROLL_SPEED * ImGui::GetStyle().FontScaleDpi * closeness;
    ImGui::SetScrollY(ImGui::GetScrollY() + direction * speed * ImGui::GetIO().DeltaTime);
    tools.drag_scrolling = true; // keep drawing frames while the mouse holds still
}

// The folded panel: the stamp icon and "Stamps" written top to bottom, like a tab on its
// side. The whole strip unfolds it.
static void draw_collapsed_panel(Tools& tools)
{
    ImVec2 corner = ImGui::GetCursorScreenPos();
    ImVec2 size = ImGui::GetContentRegionAvail();
    if (ImGui::InvisibleButton("unfold", size))
    {
        set_panel_collapsed(tools, false);
    }
    ImGui::SetItemTooltip("Show the stamps panel");

    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered())
    {
        draw->AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y),
                            ImGui::GetColorU32(ImGuiCol_ButtonHovered),
                            ImGui::GetStyle().FrameRounding);
    }
    ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    float middle = corner.x + size.x / 2.0f;
    float top = corner.y + ImGui::GetStyle().FramePadding.y;
    ImVec2 icon = ImGui::CalcTextSize(ICON_STAMP);
    draw->AddText(ImVec2(middle - icon.x / 2.0f, top), color, ICON_STAMP);
    top += icon.y + ImGui::GetStyle().ItemSpacing.y;

    // Drawn level, then its vertices turned a quarter clockwise about the text's top-left
    // corner, so it reads downward; shifted so the line's middle is on the strip's middle.
    ImVec2 text = ImGui::CalcTextSize(STAMPS_LABEL);
    ImVec2 origin(middle + text.y / 2.0f, top);
    int first = draw->VtxBuffer.Size;
    // Its own clip rectangle, covering it both level and turned: level, the text runs past the
    // strip's right edge, and Dear ImGui would drop those letters before they are turned.
    float reach = std::fmax(text.x, text.y);
    draw->PushClipRect(ImVec2(origin.x - text.y, origin.y),
                       ImVec2(origin.x + reach, origin.y + reach), false);
    draw->AddText(origin, color, STAMPS_LABEL);
    draw->PopClipRect();
    for (int i = first; i < draw->VtxBuffer.Size; i++)
    {
        ImVec2& p = draw->VtxBuffer[i].pos;
        float dx = p.x - origin.x;
        float dy = p.y - origin.y;
        p = ImVec2(origin.x - dy, origin.y + dx);
    }
}

// Folds or unfolds the stamps panel and saves that in the settings at once.
static void set_panel_collapsed(Tools& tools, bool collapsed)
{
    tools.settings.stamps_panel_collapsed = collapsed;
    settings_save(settings_path(), tools.settings);
}

// A square icon button without a background until hovered, for the panel's header.
static bool panel_button(const char* icon, const char* tooltip)
{
    float size = ImGui::GetFrameHeight();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    bool clicked = ImGui::Button(icon, ImVec2(size, size));
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", tooltip);
    return clicked;
}

// Under a stamp name field: if a stamp has that name, says saving replaces it. Returns true then.
static bool draw_replace_note(const Tools& tools, const char* name)
{
    if (name[0] == '\0' || stamps_find(tools.stamps, name) < 0)
    {
        return false;
    }
    ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextLink),
                       "Replaces the stamp \"%s\". Things already stamped don't change.", name);
    return true;
}

// A stamp's name and its own author (empty: the one in Settings), and what it holds and how big
// it is. Save keeps the changes, Cancel or Escape drops them.
static void draw_stamp_properties(Tools& tools)
{
    if (tools.open_stamp_properties)
    {
        ImGui::OpenPopup(STAMP_PROPERTIES_TITLE);
        tools.open_stamp_properties = false;
    }
    if (!ImGui::BeginPopupModal(STAMP_PROPERTIES_TITLE, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    int index = tools.properties_index;
    if (index < 0 || index >= (int)tools.stamps.size())
    {
        tools.properties_index = -1;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    Stamp& stamp = tools.stamps[(size_t)index];

    if (ImGui::IsWindowAppearing())
    {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::InputText("Name", tools.properties_name, sizeof(tools.properties_name));
    std::string hint = "Optional: uses \"" + tools.settings.author + "\" from Settings";
    ImGui::InputTextWithHint("Author", hint.c_str(), tools.properties_author,
                             sizeof(tools.properties_author));
    ImGui::SetItemTooltip("Written as the author of every copy placed from now on, e.g. the "
                          "person whose signature\nthis is. Copies already placed keep theirs.");

    ImGui::TextDisabled("Holds: %s", stamp_contents(stamp).c_str());
    if (tools.font_loaded)
    {
        double width = 0.0;
        double height = 0.0;
        stamp_size(stamp, tools.settings, tools.font, width, height);
        ImGui::TextDisabled("Size: %.0f x %.0f pt (%.0f x %.0f mm)", width, height,
                            width / POINTS_PER_MM, height / POINTS_PER_MM);
    }

    // A name another stamp has would make two with one name.
    int same = stamps_find(tools.stamps, tools.properties_name);
    bool clash = same >= 0 && same != index;
    bool ok = tools.properties_name[0] != '\0' && !clash;
    if (clash)
    {
        ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextLink),
                           "Another stamp already has this name.");
    }
    ImGui::BeginDisabled(!ok);
    bool save = ImGui::Button("Save");
    ImGui::EndDisabled();
    if (save)
    {
        if (stamp.author != tools.properties_author)
        {
            log_info("stamp \"%s\": author %s", tools.properties_name,
                     tools.properties_author[0] != '\0' ? tools.properties_author
                                                        : "from Settings");
        }
        stamp.name = tools.properties_name;
        stamp.author = tools.properties_author;
        tools.stamps_changed = true;
        tools.properties_index = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        tools.properties_index = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// Export: every stamp with a box to tick, then Export... for the file.
static void draw_export_dialog(Tools& tools)
{
    if (tools.show_export)
    {
        ImGui::OpenPopup(EXPORT_TITLE);
        tools.show_export = false;
    }
    if (!ImGui::BeginPopupModal(EXPORT_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    tools.export_choice.resize(tools.stamps.size(), 1);
    ImGui::TextUnformatted("The stamps to put in the file, with their authors and snapshots.");
    if (ImGui::SmallButton("All"))
    {
        tools.export_choice.assign(tools.stamps.size(), 1);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("None"))
    {
        tools.export_choice.assign(tools.stamps.size(), 0);
    }
    float scale = ImGui::GetStyle().FontScaleDpi;
    int chosen = 0;
    ImGui::BeginChild("export list", ImVec2(STAMP_LIST_WIDTH * scale, STAMP_LIST_HEIGHT * scale),
                      ImGuiChildFlags_Borders);
    for (size_t i = 0; i < tools.stamps.size(); i++)
    {
        bool on = tools.export_choice[i] != 0;
        ImGui::PushID((int)i);
        if (ImGui::Checkbox(tools.stamps[i].name.c_str(), &on))
        {
            tools.export_choice[i] = on ? 1 : 0;
        }
        ImGui::PopID();
        chosen += on ? 1 : 0;
    }
    ImGui::EndChild();

    ImGui::BeginDisabled(chosen == 0);
    if (ImGui::Button("Export..."))
    {
        tools.export_request = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// Import: the file's stamps with a box to tick; a name already in the list gets a choice of
// Replace, Keep both or Skip.
static void draw_import_dialog(Tools& tools)
{
    if (tools.show_import)
    {
        ImGui::OpenPopup(IMPORT_TITLE);
        tools.show_import = false;
    }
    if (!ImGui::BeginPopupModal(IMPORT_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    size_t slash = tools.import_path.find_last_of("\\/");
    std::string file_name =
        slash == std::string::npos ? tools.import_path : tools.import_path.substr(slash + 1);
    ImGui::Text("Stamps in %s. Things already stamped never change.", file_name.c_str());
    float scale = ImGui::GetStyle().FontScaleDpi;
    int chosen = 0;
    ImGui::BeginChild("import list", ImVec2(STAMP_LIST_WIDTH * scale, STAMP_LIST_HEIGHT * scale),
                      ImGuiChildFlags_Borders);
    for (size_t i = 0; i < tools.import_stamps.size(); i++)
    {
        const Stamp& stamp = tools.import_stamps[i];
        bool on = tools.import_choice[i] != 0;
        ImGui::PushID((int)i);
        if (ImGui::Checkbox(stamp.name.c_str(), &on))
        {
            tools.import_choice[i] = on ? 1 : 0;
        }
        if (!stamp.author.empty())
        {
            ImGui::SameLine();
            ImGui::TextDisabled("by %s", stamp.author.c_str());
        }
        if (stamps_find(tools.stamps, stamp.name) >= 0)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_TextLink), "already there:");
            ImGui::SameLine();
            int clash = (int)tools.import_clash[i];
            ImGui::SetNextItemWidth(ImGui::CalcTextSize("Keep both").x +
                                    ImGui::GetFrameHeight() * 2.0f);
            if (ImGui::Combo("##clash", &clash, CLASH_NAMES, 3))
            {
                tools.import_clash[i] = (ImportClash)clash;
            }
        }
        ImGui::PopID();
        chosen += on ? 1 : 0;
    }
    ImGui::EndChild();

    ImGui::BeginDisabled(chosen == 0);
    if (ImGui::Button("Import"))
    {
        import_chosen(tools);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        tools.import_stamps.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// The ticked stamps go into the list: replacing, renamed, or skipped where a name is taken;
// new ones at the end.
static void import_chosen(Tools& tools)
{
    int added = 0;
    int replaced = 0;
    for (size_t i = 0; i < tools.import_stamps.size(); i++)
    {
        if (tools.import_choice[i] == 0)
        {
            continue;
        }
        Stamp stamp = tools.import_stamps[i];
        bool taken = stamps_find(tools.stamps, stamp.name) >= 0;
        ImportClash clash = taken ? tools.import_clash[i] : ImportClash::REPLACE;
        switch (clash)
        {
            case ImportClash::SKIP:
                continue;

            case ImportClash::KEEP_BOTH:
                stamp.name = stamps_unique_name(tools.stamps, stamp.name);
                tools.stamps.push_back(stamp);
                added++;
                break;

            case ImportClash::REPLACE:
                stamps_put(tools.stamps, stamp);
                replaced += taken ? 1 : 0;
                added += taken ? 0 : 1;
                break;
        }
    }
    log_info("imported stamps from %s: %d added, %d replaced", tools.import_path.c_str(), added,
             replaced);
    tools.stamps_changed = true;
    tools.import_stamps.clear();
}

// What a stamp is made of, for its properties: "Text: APPROVED", "Ink", or a list of kinds.
static std::string stamp_contents(const Stamp& stamp)
{
    if (stamp.markups.size() == 1 && stamp.markups[0].kind == MarkupKind::TEXT)
    {
        return "Text: " + stamp.markups[0].text;
    }
    std::string list;
    for (const Markup& markup : stamp.markups)
    {
        const char* kind = "Text";
        switch (markup.kind)
        {
            case MarkupKind::TEXT:
                kind = "Text";
                break;

            case MarkupKind::INK:
                kind = "Ink";
                break;

            case MarkupKind::LINE:
                kind = "Line";
                break;

            case MarkupKind::SNAPSHOT:
                kind = "Snapshot";
                break;
        }
        list += list.empty() ? kind : std::string(", ") + kind;
    }
    return list.empty() ? "nothing" : list;
}

// The "New signature" dialog: the pad, a name, and Save as a stamp.
static void draw_signature_dialog(Tools& tools)
{
    if (tools.show_signature)
    {
        ImGui::OpenPopup(SIGNATURE_TITLE);
        tools.show_signature = false;
    }
    if (!ImGui::BeginPopupModal(SIGNATURE_TITLE, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    ImGui::TextUnformatted("Sign with the mouse or a pen. Colour and width from the toolbar.");
    draw_signature_pad(tools);
    if (ImGui::Button("Clear"))
    {
        tools.signature_strokes.clear();
        tools.signing = false;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Name").x -
                            ImGui::GetStyle().ItemInnerSpacing.x);
    bool enter = ImGui::InputText("Name", tools.signature_name, sizeof(tools.signature_name),
                                  ImGuiInputTextFlags_EnterReturnsTrue);

    bool ready = !tools.signature_strokes.empty() && tools.signature_name[0] != '\0';
    bool replacing = draw_replace_note(tools, tools.signature_name);
    ImGui::BeginDisabled(!ready);
    bool save = ImGui::Button(replacing ? "Replace stamp" : "Save as stamp") || (enter && ready);
    ImGui::EndDisabled();
    Stamp stamp;
    if (save && stamp_from_strokes(tools.signature_name, tools.signature_strokes, tools.color,
                                   tools.line_width, stamp))
    {
        // Picked right away, so the next click places it.
        size_t index = stamps_put(tools.stamps, stamp);
        tools.stamps_changed = true;
        tools_select_stamp(tools, (int)index);
        tools.signature_strokes.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        tools.signature_strokes.clear();
        tools.signing = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// The pad: white paper with a line to sign on. A left drag adds a stroke, like the Pen tool.
static void draw_signature_pad(Tools& tools)
{
    float scale = SIGNATURE_PIXELS_PER_POINT * ImGui::GetStyle().FontScaleDpi;
    ImVec2 corner = ImGui::GetCursorScreenPos();
    ImVec2 size(SIGNATURE_WIDTH * scale, SIGNATURE_HEIGHT * scale);
    ImVec2 end(corner.x + size.x, corner.y + size.y);
    ImGui::InvisibleButton("pad", size);

    // The mouse in pad points, kept on the pad.
    ImVec2 mouse = ImGui::GetIO().MousePos;
    Point here = { std::fmin(std::fmax((mouse.x - corner.x) / scale, 0.0f), SIGNATURE_WIDTH),
                   std::fmin(std::fmax((mouse.y - corner.y) / scale, 0.0f), SIGNATURE_HEIGHT) };
    if (ImGui::IsItemActivated())
    {
        tools.signature_strokes.push_back({ here });
        tools.signing = true;
    }
    else if (ImGui::IsItemActive() && tools.signing && !tools.signature_strokes.empty())
    {
        std::vector<Point>& stroke = tools.signature_strokes.back();
        double dx = here.x - stroke.back().x;
        double dy = here.y - stroke.back().y;
        if (dx * dx + dy * dy >= SIGNATURE_STEP * SIGNATURE_STEP)
        {
            stroke.push_back(here);
        }
    }
    if (!ImGui::IsItemActive())
    {
        tools.signing = false;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, end, true);
    draw->AddRectFilled(corner, end, SIGNATURE_PAPER);
    float line_y = corner.y + size.y * SIGNATURE_LINE_Y;
    float margin = SIGNATURE_MARGIN * scale;
    draw->AddLine(ImVec2(corner.x + margin, line_y), ImVec2(end.x - margin, line_y),
                  SIGNATURE_GUIDE);
    if (tools.signature_strokes.empty())
    {
        draw->AddText(ImVec2(corner.x + margin, line_y + ImGui::GetStyle().ItemSpacing.y),
                      SIGNATURE_GUIDE, "Sign here");
    }

    // Round dots at every point make round caps and joins, as the saved ink has.
    ImU32 color = ImGui::ColorConvertFloat4ToU32(
        ImVec4((float)tools.color.r, (float)tools.color.g, (float)tools.color.b, 1.0f));
    float width = (float)tools.line_width * scale;
    std::vector<ImVec2> points;
    for (const std::vector<Point>& stroke : tools.signature_strokes)
    {
        points.clear();
        for (const Point& p : stroke)
        {
            ImVec2 at(corner.x + (float)p.x * scale, corner.y + (float)p.y * scale);
            points.push_back(at);
            draw->AddCircleFilled(at, width / 2.0f, color);
        }
        draw->AddPolyline(points.data(), (int)points.size(), color, ImDrawFlags_None, width);
    }
    draw->PopClipRect();
}

// Today's date drawn as the Date tool will place it (toolbar colour and size), for its ghost;
// made again when any of that changes. The click point is the text's left edge, half way down.
static void update_date_preview(Tools& tools, ID3D11Device* device, double scale)
{
    if (tools.tool != Tool::DATE || !tools.font_loaded)
    {
        return;
    }
    std::string text = settings_format_date(tools.settings, time(nullptr));
    char key[MAX_STAMP_TEXT];
    snprintf(key, sizeof(key), "%s|%g|%g %g %g|%g", text.c_str(), tools.text_size, tools.color.r,
             tools.color.g, tools.color.b, scale);
    if (tools.date_preview_key == key)
    {
        return;
    }

    Markup markup;
    markup.kind = MarkupKind::TEXT;
    markup.text = text;
    markup.font_size = tools.text_size;
    markup.color = tools.color;
    markup_fit_text(markup, tools.font);
    markup.x = 0.0;
    markup.y = -markup.height / 2.0;
    Bitmap bitmap;
    IntRect area;
    markup_draw(markup, tools.font, scale, bitmap, area);
    texture_destroy(tools.date_preview);
    texture_create(device, bitmap, tools.date_preview);
    tools.date_preview_x = (float)area.x0;
    tools.date_preview_y = (float)area.y0;
    tools.date_preview_scale = scale;
    tools.date_preview_key = key;
}

// A light outline around the ink: every pixel within radius of ink gets the halo colour, under
// the ink.
static void add_halo(Bitmap& bitmap, int radius)
{
    int w = bitmap.width;
    int h = bitmap.height;
    std::vector<uint8_t> reach((size_t)w * (size_t)h, 0);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            uint8_t most = 0;
            for (int dy = -radius; dy <= radius; dy++)
            {
                for (int dx = -radius; dx <= radius; dx++)
                {
                    int sx = x + dx;
                    int sy = y + dy;
                    if (sx < 0 || sy < 0 || sx >= w || sy >= h ||
                        dx * dx + dy * dy > radius * radius)
                    {
                        continue;
                    }
                    uint8_t a = bitmap.pixels[((size_t)sy * w + sx) * 4 + 3];
                    most = a > most ? a : most;
                }
            }
            reach[(size_t)y * w + x] = most;
        }
    }
    for (size_t i = 0; i < reach.size(); i++)
    {
        uint8_t* p = &bitmap.pixels[i * 4];
        double ink = p[3] / 255.0;
        double halo = reach[i] / 255.0;
        double alpha = ink + halo * (1.0 - ink);
        for (int c = 0; c < 3; c++)
        {
            double value =
                alpha > 0.0 ? (p[c] * ink + HALO_RGB[c] * halo * (1.0 - ink)) / alpha : 0.0;
            p[c] = (uint8_t)(value + 0.5);
        }
        p[3] = (uint8_t)(alpha * 255.0 + 0.5);
    }
}

// The ink drawn lighter, part of the way to white.
static void lighten(Bitmap& bitmap)
{
    for (size_t i = 0; i + 3 < bitmap.pixels.size(); i += 4)
    {
        for (int c = 0; c < 3; c++)
        {
            uint8_t& value = bitmap.pixels[i + c];
            value = (uint8_t)(value + (255 - value) * LIGHTEN + 0.5);
        }
    }
}

static void copy_text(char* buffer, size_t size, const std::string& text)
{
    size_t len = text.size() < size - 1 ? text.size() : size - 1;
    memcpy(buffer, text.data(), len);
    buffer[len] = '\0';
}
