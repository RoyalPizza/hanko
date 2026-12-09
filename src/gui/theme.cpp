#include "gui/theme.hpp"

#include <cstdint>

// A theme's colours as 0xRRGGBB, and its extras.
struct Palette
{
    const char* name = "";
    const char* key = ""; // in the settings file
    bool light = false;
    uint32_t window = 0;      // the main window: toolbar, status bar
    uint32_t panel = 0;       // the stamps panel, the tab row and popups
    uint32_t title_bar = 0;   // the title row with the menus
    uint32_t frame = 0;       // fields and buttons
    uint32_t frame_hover = 0; // fields and buttons under the mouse
    uint32_t border = 0;
    uint32_t text = 0;
    uint32_t text_disabled = 0;
    uint32_t accent = 0;       // checks, sliders, the selected tab's line, focus
    uint32_t accent_soft = 0;  // the active tool, selected items, text selection
    uint32_t viewer = 0;       // around the pages
    uint32_t tab = 0;          // tabs; 0: the panel colour
    uint32_t tab_selected = 0; // the open tab; 0: the colour around the pages
    uint32_t hint = 0;
    uint8_t shadow_alpha = 0;
    float rounding = 0.0f;
    ThemePattern pattern = ThemePattern::NONE;
    uint32_t pattern_color = 0;
    uint32_t pattern_accent = 0;
    uint32_t tools[THEME_TOOL_COLORS] = {}; // all 0: tools aren't coloured
    uint32_t tool_active_text = 0;
    ThemeFont font = ThemeFont::SEGOE;
    const char* title = "";
};

// Indexed by Theme. CLASSIC keeps Dear ImGui's dark style; only its viewer colours are used.
constexpr Palette PALETTES[THEME_COUNT] = {
    { .name = "Graphite",
      .key = "graphite",
      .window = 0x202020,
      .panel = 0x1A1A1A,
      .title_bar = 0x1A1A1A,
      .frame = 0x2D2D2D,
      .frame_hover = 0x383838,
      .border = 0x303030,
      .text = 0xE6E6E6,
      .text_disabled = 0x8C8C8C,
      .accent = 0x4C8DF6,
      .accent_soft = 0x2E3F5C,
      .viewer = 0x2B2B2B,
      .hint = 0xA0A0A0,
      .shadow_alpha = 120,
      .rounding = 6.0f },
    { .name = "Daylight",
      .key = "daylight",
      .light = true,
      .window = 0xF3F3F3,
      .panel = 0xFBFBFB,
      .title_bar = 0xEBEBEB,
      .frame = 0xFFFFFF,
      .frame_hover = 0xEDEDED,
      .border = 0xDCDCDC,
      .text = 0x1B1B1B,
      .text_disabled = 0x8A8A8A,
      .accent = 0x0067C0,
      .accent_soft = 0xD6E6F7,
      .viewer = 0xE3E3E3,
      .hint = 0x707070,
      .shadow_alpha = 45,
      .rounding = 6.0f },
    { .name = "Washi",
      .key = "washi",
      .light = true,
      .window = 0xF4EFE6,
      .panel = 0xFAF7F1,
      .title_bar = 0xEBE3D5,
      .frame = 0xFFFDF9,
      .frame_hover = 0xEFE7DA,
      .border = 0xDCD2C2,
      .text = 0x2B2622,
      .text_disabled = 0x8F857A,
      .accent = 0xB8292F,
      .accent_soft = 0xF1D6D2,
      .viewer = 0xDDD4C5,
      .hint = 0x7A6F62,
      .shadow_alpha = 50,
      .rounding = 4.0f },
    { .name = "Matsuri",
      .key = "matsuri",
      .window = 0x1E2235,
      .panel = 0x262B42,
      .title_bar = 0x161A2B,
      .frame = 0x323856,
      .frame_hover = 0x3D4466,
      .border = 0x3A4062,
      .text = 0xF6EEDF,
      .text_disabled = 0x8D93B0,
      .accent = 0xFF5A3C,
      .accent_soft = 0x5B3048,
      .viewer = 0x2A2F4A,
      .tab = 0x363D63,
      .tab_selected = 0x505A8F,
      .hint = 0xC9CCE0,
      .shadow_alpha = 140,
      .rounding = 8.0f,
      .pattern = ThemePattern::SHIPPO,
      .pattern_color = 0x353B5C,
      .pattern_accent = 0xFFB627,
      .tools = { 0xFF5A3C, 0xFFB627, 0xFFE14D, 0x6BD68A, 0x35C9C9, 0x5B8DEF, 0xB57BFF },
      .tool_active_text = 0x1E2235,
      .font = ThemeFont::TEXTBOOK,
      .title = "判子" },
    { .name = "Classic",
      .key = "classic",
      .viewer = 0x46464A,
      .hint = 0xC8C8C8,
      .shadow_alpha = 90,
      .rounding = 3.0f },
};

constexpr float FRAME_PADDING_X = 8.0f;
constexpr float FRAME_PADDING_Y = 5.0f;
constexpr float ITEM_SPACING_X = 8.0f;
constexpr float ITEM_SPACING_Y = 6.0f;
constexpr float POPUP_PADDING = 14.0f;
constexpr uint8_t HOVER_ALPHA_LIGHT = 20;
constexpr uint8_t HOVER_ALPHA_DARK = 30;
constexpr float MODAL_DIM = 0.35f;
constexpr float SCROLLBAR_GRAB_MIX = 0.3f; // from the border colour toward disabled text

// Shippo, in pixels at 100%: ring spacing (and radius), dot radius, line width.
constexpr float SHIPPO_STEP = 30.0f;
constexpr float SHIPPO_DOT = 2.5f;
constexpr float SHIPPO_LINE = 1.5f;

static Theme current = Theme::GRAPHITE;
static ThemeColors colors;

static void apply_palette(const Palette& palette, ImGuiStyle& style);
static void draw_shippo(ImDrawList* draw, ImVec2 min, ImVec2 max, float scale);
static ImVec4 rgb(uint32_t value);
static ImU32 rgb_u32(uint32_t value);
static ImVec4 mix(ImVec4 a, ImVec4 b, float t);

const char* theme_name(Theme theme)
{
    return PALETTES[(int)theme].name;
}

const char* theme_key(Theme theme)
{
    return PALETTES[(int)theme].key;
}

bool theme_from_key(const std::string& key, Theme& theme)
{
    for (int i = 0; i < THEME_COUNT; i++)
    {
        if (key == PALETTES[i].key)
        {
            theme = (Theme)i;
            return true;
        }
    }
    return false;
}

void theme_apply(Theme theme, float dpi_scale)
{
    current = theme;
    const Palette& palette = PALETTES[(int)theme];
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    style.WindowRounding = 0.0f;
    colors = ThemeColors{};

    if (theme == Theme::CLASSIC)
    {
        ImGui::StyleColorsDark();
        style.FrameRounding = palette.rounding;
        colors.accent = ImGui::GetColorU32(ImGuiCol_CheckMark);
    }
    else
    {
        apply_palette(palette, style);
        colors.flat_toolbar = true;
        colors.accent = rgb_u32(palette.accent);
    }

    colors.viewer_background = rgb_u32(palette.viewer);
    colors.page_shadow = IM_COL32(0, 0, 0, palette.shadow_alpha);
    colors.hint = rgb_u32(palette.hint);
    colors.window_button_hover = palette.light ? IM_COL32(0, 0, 0, HOVER_ALPHA_LIGHT)
                                               : IM_COL32(255, 255, 255, HOVER_ALPHA_DARK);
    colors.pattern = palette.pattern;
    colors.pattern_color = rgb_u32(palette.pattern_color);
    colors.pattern_accent = rgb_u32(palette.pattern_accent);
    colors.colorful_tools = palette.tools[0] != 0;
    for (int i = 0; i < THEME_TOOL_COLORS; i++)
    {
        colors.tool_colors[i] = rgb_u32(palette.tools[i]);
    }
    colors.tool_active_text = rgb_u32(palette.tool_active_text);
    colors.font = palette.font;
    colors.title = palette.title;

    style.ScaleAllSizes(dpi_scale);
    style.FontScaleDpi = dpi_scale;
}

Theme theme_current()
{
    return current;
}

const ThemeColors& theme_colors()
{
    return colors;
}

void theme_draw_pattern(ImDrawList* draw, ImVec2 min, ImVec2 max, float dpi_scale)
{
    switch (colors.pattern)
    {
        case ThemePattern::NONE:
            return;

        case ThemePattern::SHIPPO:
            draw->PushClipRect(min, max, true);
            draw_shippo(draw, min, max, dpi_scale);
            draw->PopClipRect();
            return;
    }
}

// Shapes and every colour from the palette; the rest from Dear ImGui's light or dark style.
static void apply_palette(const Palette& palette, ImGuiStyle& style)
{
    if (palette.light)
    {
        ImGui::StyleColorsLight();
    }
    else
    {
        ImGui::StyleColorsDark();
    }

    style.FrameRounding = palette.rounding;
    style.PopupRounding = palette.rounding;
    style.GrabRounding = palette.rounding;
    style.TabRounding = palette.rounding;
    style.ScrollbarRounding = palette.rounding;
    style.ChildRounding = 0.0f;
    style.FramePadding = ImVec2(FRAME_PADDING_X, FRAME_PADDING_Y);
    style.ItemSpacing = ImVec2(ITEM_SPACING_X, ITEM_SPACING_Y);
    style.WindowPadding = ImVec2(POPUP_PADDING, POPUP_PADDING);
    style.FrameBorderSize = palette.light ? 1.0f : 0.0f; // light fields need an edge
    style.PopupBorderSize = 1.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.TabBorderSize = 0.0f;

    ImVec4* set = style.Colors;
    ImVec4 accent = rgb(palette.accent);
    ImVec4 soft = rgb(palette.accent_soft);
    ImVec4 frame = rgb(palette.frame);
    ImVec4 hover = rgb(palette.frame_hover);
    ImVec4 border = rgb(palette.border);
    ImVec4 window = rgb(palette.window);
    ImVec4 panel = rgb(palette.panel);
    ImVec4 none = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    set[ImGuiCol_Text] = rgb(palette.text);
    set[ImGuiCol_TextDisabled] = rgb(palette.text_disabled);
    set[ImGuiCol_WindowBg] = window;
    set[ImGuiCol_ChildBg] = panel;
    set[ImGuiCol_PopupBg] = panel;
    set[ImGuiCol_Border] = border;
    set[ImGuiCol_BorderShadow] = none;
    set[ImGuiCol_FrameBg] = frame;
    set[ImGuiCol_FrameBgHovered] = hover;
    set[ImGuiCol_FrameBgActive] = hover;
    set[ImGuiCol_TitleBg] = window;
    set[ImGuiCol_TitleBgActive] = window;
    set[ImGuiCol_TitleBgCollapsed] = window;
    set[ImGuiCol_MenuBarBg] = rgb(palette.title_bar);
    set[ImGuiCol_ScrollbarBg] = none;
    set[ImGuiCol_ScrollbarGrab] = mix(border, rgb(palette.text_disabled), SCROLLBAR_GRAB_MIX);
    set[ImGuiCol_ScrollbarGrabHovered] = rgb(palette.text_disabled);
    set[ImGuiCol_ScrollbarGrabActive] = accent;
    set[ImGuiCol_CheckMark] = accent;
    set[ImGuiCol_SliderGrab] = accent;
    set[ImGuiCol_SliderGrabActive] = accent;
    set[ImGuiCol_Button] = frame;
    set[ImGuiCol_ButtonHovered] = hover;
    set[ImGuiCol_ButtonActive] = soft;
    set[ImGuiCol_Header] = soft;
    set[ImGuiCol_HeaderHovered] = hover;
    set[ImGuiCol_HeaderActive] = soft;
    set[ImGuiCol_Separator] = border;
    set[ImGuiCol_SeparatorHovered] = accent;
    set[ImGuiCol_SeparatorActive] = accent;
    set[ImGuiCol_ResizeGrip] = none;
    set[ImGuiCol_InputTextCursor] = rgb(palette.text);
    ImVec4 tab = palette.tab != 0 ? rgb(palette.tab) : panel;
    ImVec4 tab_selected = rgb(palette.tab_selected != 0 ? palette.tab_selected : palette.viewer);
    set[ImGuiCol_Tab] = tab;
    set[ImGuiCol_TabHovered] = palette.tab_selected != 0 ? tab_selected : hover;
    set[ImGuiCol_TabSelected] = tab_selected;
    set[ImGuiCol_TabSelectedOverline] = accent;
    set[ImGuiCol_TabDimmed] = tab;
    set[ImGuiCol_TabDimmedSelected] = tab_selected;
    set[ImGuiCol_TabDimmedSelectedOverline] = accent;
    set[ImGuiCol_TextLink] = accent;
    set[ImGuiCol_TextSelectedBg] = soft;
    set[ImGuiCol_DragDropTarget] = accent;
    set[ImGuiCol_NavCursor] = accent;
    set[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, MODAL_DIM);
}

// Shippo (seven treasures): rings on every other grid point, each passing through its
// neighbours' centres so they interlock, and a dot in the middle of each petal.
static void draw_shippo(ImDrawList* draw, ImVec2 min, ImVec2 max, float scale)
{
    float step = SHIPPO_STEP * scale;
    int columns = (int)((max.x - min.x) / step) + 2;
    int rows = (int)((max.y - min.y) / step) + 2;
    float line = SHIPPO_LINE * scale;
    for (int j = -1; j <= rows; j++)
    {
        for (int i = -1; i <= columns; i++)
        {
            ImVec2 center(min.x + (float)i * step, min.y + (float)j * step);
            if ((i + j) % 2 == 0)
            {
                draw->AddCircle(center, step, colors.pattern_color, 0, line);
            }
            else
            {
                draw->AddCircleFilled(center, SHIPPO_DOT * scale, colors.pattern_accent);
            }
        }
    }
}

static ImVec4 rgb(uint32_t value)
{
    return ImVec4((float)((value >> 16) & 0xFF) / 255.0f, (float)((value >> 8) & 0xFF) / 255.0f,
                  (float)(value & 0xFF) / 255.0f, 1.0f);
}

static ImU32 rgb_u32(uint32_t value)
{
    return IM_COL32((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF, 255);
}

static ImVec4 mix(ImVec4 a, ImVec4 b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f);
}
