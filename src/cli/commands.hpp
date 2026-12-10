#pragma once

#include <string>
#include <vector>

// The CLI commands. Each takes the arguments after the command name and returns the process
// exit code.

constexpr int EXIT_OK = 0;
constexpr int EXIT_FAILED = 1;

// info <file.pdf>: version, xref kind, page sizes, rotation, annotation counts.
int command_info(const std::vector<std::string>& arguments);

// dump <file.pdf> [trailer | <number> [stream] | annots <page>]: objects as PDF syntax.
int command_dump(const std::vector<std::string>& arguments);

// annotate <in.pdf> <out.pdf> [page]: writes a copy with a test square annotation appended as
// an incremental update.
int command_annotate(const std::vector<std::string>& arguments);

// render <file.pdf> <page> <out.bmp> [dpi] [--no-annotations]: draws a page to a BMP file.
int command_render(const std::vector<std::string>& arguments);

// stamp <in.pdf> <out.pdf> <page> <x> <y> <stamp> | text "your text": writes a copy with a
// stamp's markups (or plain text), centred on (x, y) in display points (top-left origin, as the
// page is shown).
int command_stamp(const std::vector<std::string>& arguments);

// snapshot <from.pdf> <page> <x> <y> <width> <height> <in.pdf> <out.pdf> <page> <x> <y>: copies
// the box of a page of from.pdf (display points) and writes a copy of in.pdf with it placed as a
// snapshot stamp, its top-left corner at (x, y) of the page.
int command_snapshot(const std::vector<std::string>& arguments);

// save-stamp <file.pdf> <page> <name> <annotation number>...: the markups (text, ink, lines)
// with those object numbers on the page become one stamp in the stamps file, as "Save as
// stamp" in the viewer does. A stamp with the same name is replaced. The PDF isn't changed.
int command_save_stamp(const std::vector<std::string>& arguments);

// add-page <in.pdf> <out.pdf> <after page>...: writes a copy of in.pdf with a blank page
// after each page given (1-based, counted as the pages are at that point), the same size and
// rotation as that page, as an incremental update.
int command_add_page(const std::vector<std::string>& arguments);

// export-stamps <out.hanko-stamps> [stamp name]...: the named stamps (all if none) from the
// stamps file into one export file, snapshots included.
int command_export_stamps(const std::vector<std::string>& arguments);

// import-stamps <file.hanko-stamps>: adds the file's stamps to the stamps file; a stamp with the
// same name is replaced in place.
int command_import_stamps(const std::vector<std::string>& arguments);

// test: runs the built-in tests.
int command_test(const std::vector<std::string>& arguments);
