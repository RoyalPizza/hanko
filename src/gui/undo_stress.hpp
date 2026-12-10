#pragma once

#include "gui/editor.hpp"

#include <cstdint>
#include <string>
#include <vector>

// --test-undo-stress: random edits on the active tab, made the way a person makes them (the
// mouse for moves and resizes, Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z for undo and redo, the tools'
// calls for placing), with the tab checked after every frame against a model of the history:
// each whole action is one step, undo and redo land exactly on the states they should, and
// clicks that change nothing add no step.

enum class StressKey
{
    NONE,
    UNDO,       // Ctrl+Z
    REDO,       // Ctrl+Y
    REDO_SHIFT, // Ctrl+Shift+Z
};

// One frame of a gesture: the mouse, the left button, and a key chord pressed (let go the
// frame after).
struct StressFrame
{
    float x = 0.0f;
    float y = 0.0f;
    bool down = false;
    StressKey key = StressKey::NONE;
};

struct UndoStress
{
    bool running = false;
    int gestures_left = 0;
    uint32_t random = 0;
    std::string out_path;            // saved here at the end
    int wait_frames = 0;             // frames before the first gesture, while the page is laid out
    std::vector<StressFrame> frames; // what is left of the current gesture
    StressKey key_down = StressKey::NONE; // pressed last frame, let go this one
    StressKey frame_key = StressKey::NONE;
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;

    // The model: every state the history holds, and where the tab is in it.
    std::vector<std::string> history;
    size_t at = 0;
    bool gesture_recorded = false; // the current gesture's change is already a step

    int gestures = 0;
    int frames_run = 0;
    int counts[16] = {}; // per kind of gesture
    int kind = 0;        // the current gesture's
    int failures = 0;
    size_t most_markups = 0;
    size_t most_pages = 0;
};

// Starts the test on the tab open now; saves the result to out_path at the end.
void undo_stress_start(UndoStress& stress, int gestures, const std::string& out_path);

// Before ImGui::NewFrame: this frame's mouse and keys, or an edit made through the editor.
void undo_stress_input(UndoStress& stress, DocumentTab& tab, Tools& tools);

// After the frame: checks the tab against the model. Returns false once the test is done.
bool undo_stress_check(UndoStress& stress, DocumentTab& tab);
