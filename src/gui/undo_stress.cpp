#include "gui/undo_stress.hpp"

#include "log.hpp"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <string>

constexpr int STRESS_WAIT_FRAMES = 5; // for the page to be laid out first
constexpr int MOVE_FRAMES = 4;        // a drag goes from its start to its end over these
constexpr int MAX_FAILURES_LOGGED = 20;
constexpr int MAX_BURST = 30; // undo or redo pressed up to this many times in a row

// The kinds of gesture, for the counts at the end.
enum StressKind
{
    KIND_STAMP,
    KIND_TEXT,
    KIND_LINE,
    KIND_PAGE,
    KIND_DELETE,
    KIND_SELECT,
    KIND_DRAG,
    KIND_CLICK,
    KIND_RESIZE,
    KIND_HANDLE_CLICK,
    KIND_UNDO,
    KIND_REDO,
    KIND_DRAG_UNDO,
    KIND_ZOOM,
    KIND_COUNT,
};
static const char* KIND_NAMES[KIND_COUNT] = {
    "stamps", "texts",   "lines",         "pages",       "deletes",     "selects",        "drags",
    "clicks", "resizes", "handle clicks", "undo bursts", "redo bursts", "undos mid-drag", "zooms",
};

static void plan_gesture(UndoStress& stress, DocumentTab& tab, Tools& tools);
static void add_press(UndoStress& stress, float x, float y, float dx, float dy, bool undo_midway);
static void add_keys(UndoStress& stress, StressKey key, int times);
static uint32_t next_random(UndoStress& stress);
static int random_between(UndoStress& stress, int low, int high);
static void fail(UndoStress& stress, const char* what, const std::string& expected,
                 const std::string& found);

void undo_stress_start(UndoStress& stress, int gestures, const std::string& out_path)
{
    stress = UndoStress{};
    stress.running = gestures > 0;
    stress.gestures_left = gestures;
    stress.random = 0x9E3779B9u ^ (uint32_t)gestures; // another count, another run
    stress.out_path = out_path;
    stress.wait_frames = STRESS_WAIT_FRAMES;
    // Each event in the frame it is sent, so the checks know which frame did what.
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    log_info("undo stress: %d gestures", gestures);
}

void undo_stress_input(UndoStress& stress, DocumentTab& tab, Tools& tools)
{
    ImGuiIO& io = ImGui::GetIO();
    stress.frame_key = StressKey::NONE;
    if (stress.key_down != StressKey::NONE)
    {
        io.AddKeyEvent(stress.key_down == StressKey::UNDO   ? ImGuiKey_Z
                       : stress.key_down == StressKey::REDO ? ImGuiKey_Y
                                                            : ImGuiKey_Z,
                       false);
        io.AddKeyEvent(ImGuiKey_LeftShift, false);
        io.AddKeyEvent(ImGuiMod_Shift, false);
        io.AddKeyEvent(ImGuiKey_LeftCtrl, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        stress.key_down = StressKey::NONE;
    }
    if (stress.history.empty())
    {
        stress.history.push_back(editor_state_text(tab));
        stress.at = 0;
    }
    if (stress.wait_frames > 0)
    {
        stress.wait_frames--;
        return;
    }
    if (stress.frames.empty())
    {
        stress.gesture_recorded = false;
        plan_gesture(stress, tab, tools);
    }
    if (stress.frames.empty())
    {
        return;
    }

    StressFrame frame = stress.frames.front();
    stress.frames.erase(stress.frames.begin());
    stress.mouse_x = frame.x;
    stress.mouse_y = frame.y;
    io.AddMousePosEvent(frame.x, frame.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, frame.down);
    if (frame.key != StressKey::NONE)
    {
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_LeftCtrl, true);
        if (frame.key == StressKey::REDO_SHIFT)
        {
            io.AddKeyEvent(ImGuiMod_Shift, true);
            io.AddKeyEvent(ImGuiKey_LeftShift, true);
        }
        io.AddKeyEvent(frame.key == StressKey::REDO ? ImGuiKey_Y : ImGuiKey_Z, true);
        stress.key_down = frame.key;
        stress.frame_key = frame.key;
    }
}

bool undo_stress_check(UndoStress& stress, DocumentTab& tab)
{
    if (stress.history.empty() || stress.wait_frames > 0)
    {
        return true;
    }
    stress.frames_run++;
    std::string now = editor_state_text(tab);
    if (stress.frame_key == StressKey::UNDO)
    {
        stress.at -= stress.at > 0 ? 1 : 0;
        if (!stress.history[stress.at].empty() && now != stress.history[stress.at])
        {
            fail(stress, "undo", stress.history[stress.at], now);
        }
        stress.history[stress.at] = now; // known from here, also after a mismatch
        stress.gesture_recorded = false;
    }
    else if (stress.frame_key != StressKey::NONE)
    {
        stress.at += stress.at + 1 < stress.history.size() ? 1 : 0;
        if (!stress.history[stress.at].empty() && now != stress.history[stress.at])
        {
            fail(stress, "redo", stress.history[stress.at], now);
        }
        stress.history[stress.at] = now; // known from here, also after a mismatch
        stress.gesture_recorded = false;
    }
    else if (now != stress.history[stress.at])
    {
        // A change: the first of this gesture is a new step; the rest of it is the same step.
        if (stress.gesture_recorded)
        {
            stress.history[stress.at] = now;
        }
        else
        {
            stress.history.resize(stress.at + 1);
            stress.history.push_back(now);
            stress.at++;
            if (stress.history.size() > MAX_UNDO_STEPS + 1)
            {
                stress.history.erase(stress.history.begin());
                stress.at--;
            }
            stress.gesture_recorded = true;
        }
    }

    // The tab's history must be as long as the model's on both sides.
    size_t redo_steps = stress.history.size() - 1 - stress.at;
    if (tab.undo.size() != stress.at || tab.redo.size() != redo_steps)
    {
        char expected[64];
        char found[64];
        snprintf(expected, sizeof(expected), "%zu undo, %zu redo", stress.at, redo_steps);
        snprintf(found, sizeof(found), "%zu undo, %zu redo", tab.undo.size(), tab.redo.size());
        fail(stress, "history length", expected, found);
        // Follow the tab from here, so one mistake isn't reported on every frame after it.
        stress.history.assign(tab.undo.size() + tab.redo.size() + 1, std::string());
        stress.at = tab.undo.size();
        stress.history[stress.at] = now;
    }
    for (const EditorMarkup& markup : tab.markups)
    {
        if (markup.page_index >= tab.viewer.document.pages.size() ||
            markup.markup.page_index != markup.page_index)
        {
            fail(stress, "markup page", "a page of the document", "a page past the end");
            break;
        }
    }
    stress.most_markups = std::max(stress.most_markups, tab.markups.size());
    stress.most_pages = std::max(stress.most_pages, tab.viewer.document.pages.size());

    if (stress.gestures_left > 0 || !stress.frames.empty() || stress.key_down != StressKey::NONE)
    {
        return true;
    }

    // Done: the counts, then the result saved for checking with the CLI.
    std::string counts;
    for (int k = 0; k < KIND_COUNT; k++)
    {
        counts += (k > 0 ? ", " : "") + std::to_string(stress.counts[k]) + " " + KIND_NAMES[k];
    }
    log_info("undo stress: %d gestures in %d frames: %s", stress.gestures, stress.frames_run,
             counts.c_str());
    log_info("undo stress: up to %zu markups and %zu pages; history ends at %zu undo, %zu redo",
             stress.most_markups, stress.most_pages, tab.undo.size(), tab.redo.size());
    if (!stress.out_path.empty() && !editor_save(tab, stress.out_path))
    {
        fail(stress, "save", stress.out_path, "not saved");
    }
    log_info("undo stress: %d failed", stress.failures);
    stress.running = false;
    return false;
}

// The next gesture: either an edit made at once through the editor (then one quiet frame for
// the check), or frames of mouse and keys.
static void plan_gesture(UndoStress& stress, DocumentTab& tab, Tools& tools)
{
    if (stress.gestures_left <= 0)
    {
        return;
    }
    stress.gestures_left--;
    stress.gestures++;
    StressFrame rest;
    rest.x = stress.mouse_x;
    rest.y = stress.mouse_y;
    int roll = random_between(stress, 0, 99);
    double x = random_between(stress, 30, 520);
    double y = random_between(stress, 30, 700);
    char text[32];
    StressKind kind = KIND_SELECT;
    if (roll < 10 && !tools.stamps.empty())
    {
        kind = KIND_STAMP;
        editor_place_stamp(tab, tools, random_between(stress, 0, (int)tools.stamps.size() - 1), 0,
                           x, y);
    }
    else if (roll < 16)
    {
        kind = KIND_TEXT;
        snprintf(text, sizeof(text), "stress %d", stress.gestures);
        editor_place_text(tab, tools, 0, x, y, text, "Text");
    }
    else if (roll < 20)
    {
        kind = KIND_LINE;
        editor_place_line(tab, tools, 0, x, y, x + random_between(stress, -80, 80),
                          y + random_between(stress, -80, 80));
    }
    else if (roll < 23)
    {
        kind = KIND_PAGE;
        int pages = (int)tab.viewer.document.pages.size();
        editor_insert_blank_page(tab, (size_t)random_between(stress, 0, pages - 1));
        tab.viewer.page_request = 0; // back to page 1, where the markups are
    }
    else if (roll < 28)
    {
        kind = KIND_DELETE;
        editor_delete_selected(tab);
    }
    else if (roll < 38)
    {
        // One to three markups on page 1, as clicks and Ctrl+clicks would (not a change).
        kind = KIND_SELECT;
        std::vector<size_t> candidates;
        for (size_t i = 0; i < tab.markups.size(); i++)
        {
            tab.markups[i].selected = false;
            if (!tab.markups[i].deleted && tab.markups[i].page_index == 0 &&
                tab.markups[i].selectable)
            {
                candidates.push_back(i);
            }
        }
        int picks = random_between(stress, 1, 3);
        for (int k = 0; k < picks && !candidates.empty(); k++)
        {
            tab.markups[candidates[(size_t)random_between(stress, 0, (int)candidates.size() - 1)]]
                .selected = true;
        }
    }
    else if (roll < 74)
    {
        // Mouse on the selection: a drag (one step), a click (none), a handle dragged (one
        // step) or clicked (none), or a drag with Ctrl+Z pressed half way.
        bool handle = roll >= 55 && roll < 70;
        int spot = handle ? random_between(stress, 0, 7) : -1;
        float px = 0.0f;
        float py = 0.0f;
        if (editor_test_spot(tab, spot, px, py))
        {
            bool click = roll >= 50 && roll < 55 ? true : roll >= 66 && roll < 70;
            bool undo_midway = roll >= 70;
            float dx = click ? 0.0f : (float)random_between(stress, -90, 90);
            float dy = click ? 0.0f : (float)random_between(stress, -90, 90);
            if (!click && dx * dx + dy * dy < 400.0f)
            {
                dx += 25.0f; // past the drag threshold
            }
            kind = undo_midway ? KIND_DRAG_UNDO
                   : handle    ? (click ? KIND_HANDLE_CLICK : KIND_RESIZE)
                               : (click ? KIND_CLICK : KIND_DRAG);
            add_press(stress, px, py, dx, dy, undo_midway);
        }
    }
    else if (roll < 86)
    {
        kind = KIND_UNDO;
        add_keys(stress, StressKey::UNDO,
                 random_between(stress, 0, 3) == 0 ? random_between(stress, 2, MAX_BURST) : 1);
    }
    else if (roll < 97)
    {
        kind = KIND_REDO;
        add_keys(stress, random_between(stress, 0, 1) ? StressKey::REDO : StressKey::REDO_SHIFT,
                 random_between(stress, 0, 3) == 0 ? random_between(stress, 2, MAX_BURST) : 1);
    }
    else
    {
        // A new zoom: every markup drawn again, at the new size.
        kind = KIND_ZOOM;
        const double zooms[] = { 0.75, 1.0, 1.25, 1.5 };
        tab.viewer.zoom_request = ZoomRequest::EXACT;
        tab.viewer.zoom_target = zooms[random_between(stress, 0, 3)];
        tab.viewer.page_request = 0;
    }
    stress.counts[kind]++;
    stress.kind = kind;
    if (stress.frames.empty())
    {
        stress.frames.push_back(rest);
    }
}

// Left button pressed at (x, y), moved by (dx, dy) over a few frames and let go, with a frame
// before and after so the press and the release are each a frame of their own.
static void add_press(UndoStress& stress, float x, float y, float dx, float dy, bool undo_midway)
{
    StressFrame frame;
    frame.x = x;
    frame.y = y;
    stress.frames.push_back(frame);
    frame.down = true;
    stress.frames.push_back(frame);
    for (int k = 1; k <= MOVE_FRAMES; k++)
    {
        frame.x = x + dx * (float)k / (float)MOVE_FRAMES;
        frame.y = y + dy * (float)k / (float)MOVE_FRAMES;
        stress.frames.push_back(frame);
        if (undo_midway && k == MOVE_FRAMES / 2)
        {
            frame.key = StressKey::UNDO;
            stress.frames.push_back(frame);
            frame.key = StressKey::NONE;
            stress.frames.push_back(frame);
        }
    }
    frame.down = false;
    stress.frames.push_back(frame);
    stress.frames.push_back(frame);
}

// The chord pressed times times, a quiet frame after each (a key can't be pressed again in the
// frame it is let go).
static void add_keys(UndoStress& stress, StressKey key, int times)
{
    StressFrame frame;
    frame.x = stress.mouse_x;
    frame.y = stress.mouse_y;
    for (int k = 0; k < times; k++)
    {
        frame.key = key;
        stress.frames.push_back(frame);
        frame.key = StressKey::NONE;
        stress.frames.push_back(frame);
    }
}

// xorshift32: the same run every time.
static uint32_t next_random(UndoStress& stress)
{
    uint32_t x = stress.random;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    stress.random = x;
    return x;
}

static int random_between(UndoStress& stress, int low, int high)
{
    if (high <= low)
    {
        return low;
    }
    return low + (int)(next_random(stress) % (uint32_t)(high - low + 1));
}

// Logs where the tab and the model part, from the first line that differs.
static void fail(UndoStress& stress, const char* what, const std::string& expected,
                 const std::string& found)
{
    stress.failures++;
    if (stress.failures > MAX_FAILURES_LOGGED)
    {
        return;
    }
    size_t start = 0;
    while (start < expected.size() && start < found.size() && expected[start] == found[start])
    {
        start++;
    }
    size_t line = expected.rfind('\n', start == 0 ? 0 : start - 1);
    line = line == std::string::npos ? 0 : line + 1;
    log_error("undo stress: gesture %d (%s), %s: expected \"%.120s\", found \"%.120s\"",
              stress.gestures, KIND_NAMES[stress.kind], what,
              expected.c_str() + std::min(line, expected.size()),
              found.c_str() + std::min(line, found.size()));
}
