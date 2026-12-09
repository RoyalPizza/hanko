#include "gui/tools.hpp"

#include "gui/icons.hpp"
#include "log.hpp"

#include "imgui.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

// The sample's markup blue (#0255D6).
constexpr Color DEFAULT_COLOR = { 2.0 / 255.0, 85.0 / 255.0, 214.0 / 255.0 };
constexpr int STAMP_KEYS = 9;
constexpr float PREVIEW_POINTS_SCALE = 1.5f; // preview pixels per point, before monitor scale
constexpr float PREVIEW_MAX_WIDTH = 190.0f;
constexpr float PREVIEW_MAX_HEIGHT = 80.0f;
constexpr float SIZE_FIELD_WIDTH = 70.0f;
constexpr double MIN_TEXT_SIZE = 4.0;
constexpr double MAX_TEXT_SIZE = 96.0;
constexpr double MIN_LINE_WIDTH = 0.25;
constexpr double MAX_LINE_WIDTH = 12.0;
constexpr const char* STAMP_DRAG = "stamp";
constexpr const char* SETTINGS_TITLE = "Settings";
constexpr const char* NAME_TITLE = "Save as stamp";
constexpr const char* RENAME_TITLE = "Rename stamp";
constexpr const char* DELETE_TITLE = "Delete stamp";

struct ToolButton
{
    const char* label;
    const char* tooltip;
    Tool tool;
    ImGuiKey key;
};

constexpr ToolButton TOOL_BUTTONS[] = {
    { ICON_SELECT, "Select and move markups (V)", Tool::SELECT, ImGuiKey_V },
    { ICON_HAND, "Hand: drag to pan (H)", Tool::HAND, ImGuiKey_H },
    { ICON_TEXT, "Text: click on the page and type, Enter to finish (T)", Tool::TEXT, ImGuiKey_T },
    { ICON_DATE, "Date: click to place today's date (D)", Tool::DATE, ImGuiKey_D },
    { ICON_LINE, "Line: drag for a straight line (L)", Tool::LINE, ImGuiKey_L },
    { ICON_PEN, "Pen: drag to draw freehand (P)", Tool::PEN, ImGuiKey_P },
    { ICON_SNAPSHOT, "Snapshot: drag a box to copy that part of the page as a new stamp (S)",
      Tool::SNAPSHOT, ImGuiKey_S },
};

static void rebuild_previews(Tools& tools, ID3D11Device* device, double scale);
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
    for (const ToolButton& button : TOOL_BUTTONS)
    {
        bool active = tools.tool == button.tool;
        if (active)
        {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        if (ImGui::Button(button.label))
        {
            tools_select(tools, button.tool);
        }
        if (active)
        {
            ImGui::PopStyleColor();
        }
        ImGui::SetItemTooltip("%s", button.tooltip);
        ImGui::SameLine();
    }

    float color[3] = { (float)tools.color.r, (float)tools.color.g, (float)tools.color.b };
    if (ImGui::ColorEdit3("##color", color, ImGuiColorEditFlags_NoInputs))
    {
        tools.color = { color[0], color[1], color[2] };
    }
    ImGui::SetItemTooltip("Colour of new markups");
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
    for (const ToolButton& button : TOOL_BUTTONS)
    {
        if (ImGui::IsKeyPressed(button.key, false))
        {
            tools_select(tools, button.tool);
        }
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
        stamps_save(stamps_path(), tools.stamps);
        tools.stamps_changed = false;
        tools.previews_scale = 0.0; // rebuild
    }
    double scale = PREVIEW_POINTS_SCALE * dpi_scale;
    if (tools.previews_scale != scale || tools.previews.size() != tools.stamps.size())
    {
        rebuild_previews(tools, device, scale);
    }

    ImGui::TextUnformatted(ICON_STAMP "  Stamps");
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Keys 1-9 pick the first nine. Drag to reorder, right click to rename.");
    ImGui::PopStyleColor();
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
        if (ImGui::BeginDragDropTarget())
        {
            const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(STAMP_DRAG);
            if (payload != nullptr && payload->DataSize == sizeof(int))
            {
                memcpy(&move_from, payload->Data, sizeof(int));
                move_to = (int)i;
            }
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopupContextItem("stamp menu"))
        {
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

    // Changes after the loop, so the list isn't edited while it is drawn.
    if (move_from >= 0 && move_to >= 0 && move_from != move_to &&
        move_from < (int)tools.stamps.size())
    {
        Stamp moved = tools.stamps[(size_t)move_from];
        tools.stamps.erase(tools.stamps.begin() + move_from);
        tools.stamps.insert(tools.stamps.begin() + move_to, moved);
        tools.stamps_changed = true;
        tools_select(tools, Tool::SELECT);
    }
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
            ImGui::Text("%zu markup(s). Today's date in their text becomes {date}.",
                        tools.stamp_source.size());
        }
        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        bool enter = ImGui::InputText("Name", tools.stamp_name, sizeof(tools.stamp_name),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        bool named = tools.stamp_name[0] != '\0';
        ImGui::BeginDisabled(!named);
        bool save = ImGui::Button("Save") || (enter && named);
        ImGui::EndDisabled();
        if (save)
        {
            Stamp stamp;
            stamp_from_markups(tools.stamp_name, tools.stamp_source, tools.settings, time(nullptr),
                               stamp);
            tools.stamps.push_back(stamp);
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
        ImGui::TextDisabled("Saved in %s", settings_path().c_str());
        if (ImGui::Button("Save"))
        {
            tools.settings.author = tools.author;
            tools.settings.date_format = tools.date_format;
            settings_save(settings_path(), tools.settings);
            tools.previews_scale = 0.0; // dates in previews
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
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
        texture_create(device, bitmap, tools.previews[i]);
    }
    tools.previews_scale = scale;
}

static void copy_text(char* buffer, size_t size, const std::string& text)
{
    size_t len = text.size() < size - 1 ? text.size() : size - 1;
    memcpy(buffer, text.data(), len);
    buffer[len] = '\0';
}
