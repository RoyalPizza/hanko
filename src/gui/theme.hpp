#pragma once

#include "imgui.h"

#include <string>

// The look of the viewer: Dear ImGui's colours and shapes, plus what we draw ourselves (the
// area around the pages and its pattern, tool colours, the window buttons, a Japanese name in
// the title row). Picked in Settings and saved by name in hanko.ini.

enum class Theme
{
    GRAPHITE, // neutral dark, blue accent (the default)
    DAYLIGHT, // light grey, like Windows 11 apps, blue accent
    WASHI,    // warm paper, the seal's red as accent
    MATSURI,  // festival night: navy, bright colours, every tool its own colour, rings
    CLASSIC,  // Dear ImGui's dark style, the look before themes
};

constexpr int THEME_COUNT = 5;
constexpr int THEME_TOOL_COLORS = 7; // one per toolbar tool, in toolbar order

// What is drawn behind the pages.
enum class ThemePattern
{
    NONE,
    SHIPPO, // interlocking rings with a dot in each
};

// The UI font: Segoe UI, or UD Digi Kyokasho (a Japanese textbook font, friendly and
// hand-drawn). Both come with Windows.
enum class ThemeFont
{
    SEGOE,
    TEXTBOOK,
};

constexpr int THEME_FONT_COUNT = 2;

// The current theme's colours and extras beyond Dear ImGui's style.
struct ThemeColors
{
    ImU32 viewer_background = 0; // around the pages
    ImU32 page_shadow = 0;
    ImU32 hint = 0;                // text on the empty viewer
    ImU32 window_button_hover = 0; // minimize and maximize
    ImU32 accent = 0;
    bool flat_toolbar = false; // toolbar buttons without a background until hovered
    ThemePattern pattern = ThemePattern::NONE;
    ImU32 pattern_color = 0;
    ImU32 pattern_accent = 0;
    bool colorful_tools = false;
    ImU32 tool_colors[THEME_TOOL_COLORS] = {};
    ImU32 tool_active_text = 0; // the icon on an active tool's coloured button
    ThemeFont font = ThemeFont::SEGOE;
    const char* title = ""; // a name in the middle of the title row, or empty
};

// The theme's name for people, e.g. "Graphite".
const char* theme_name(Theme theme);

// The theme's name in the settings file, e.g. "graphite".
const char* theme_key(Theme theme);

// The theme with this settings name. Returns false (and leaves theme alone) for an unknown one.
bool theme_from_key(const std::string& key, Theme& theme);

// Sets Dear ImGui's style for the theme at this monitor scale, and the theme's own colours.
void theme_apply(Theme theme, float dpi_scale);

// The current theme and its own colours.
Theme theme_current();
const ThemeColors& theme_colors();

// Draws the theme's pattern into the rectangle (screen pixels), anchored to its corner.
void theme_draw_pattern(ImDrawList* draw, ImVec2 min, ImVec2 max, float dpi_scale);
