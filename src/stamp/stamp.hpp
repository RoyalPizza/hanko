#pragma once

#include "font/pdf_font.hpp"
#include "ini.hpp"
#include "render/bitmap.hpp"
#include "settings.hpp"
#include "stamp/markup.hpp"

#include <ctime>
#include <string>
#include <vector>

constexpr const char* STAMPS_EXPORT_EXTENSION = "hanko-stamps";

// Stamps: saved groups of markups (text, ink, lines, snapshots), placed together with one click.
// Text in a stamp may contain {date}, {time} and {author}, filled in when it is placed. Kept in
// %APPDATA%\Hanko\stamps.ini: a [stamp] section with its name, then one [markup] section per
// markup.

struct Stamp
{
    std::string name;
    // Written as the author (/T) of every markup placed from it, e.g. the person whose
    // signature it is when several people sign on one computer. Empty: the settings' author.
    std::string author;
    // Positions relative to the stamp's top-left corner, in display points. Each markup's own
    // page, author and times are ignored; placing sets them.
    std::vector<Markup> markups;
};

// The stamps file in the app's AppData folder.
std::string stamps_path();

// The stamps used when there is no file yet: a check mark. (Dates have the Date tool.)
void stamps_default(std::vector<Stamp>& stamps);

// Reads stamps from an INI file. Returns false if there are none.
bool stamps_from_ini(const IniFile& file, std::vector<Stamp>& stamps);

// The stamps as INI sections.
void stamps_to_ini(const std::vector<Stamp>& stamps, IniFile& file);

// Reads stamps from path, and their snapshots from the "snapshots" folder next to it. Returns
// false if the file doesn't exist or has no stamps.
bool stamps_load(const std::string& path, std::vector<Stamp>& stamps);

// Writes stamps to path. Snapshots without a file yet are written to the "snapshots" folder
// next to it first, and get their file name. Logs and returns false on failure.
bool stamps_save(const std::string& path, std::vector<Stamp>& stamps);

// The index of the first stamp with this name, or -1.
int stamps_find(const std::vector<Stamp>& stamps, const std::string& name);

// Puts the stamp in the list: in place of the first one with its name (same position, so the
// same number key, and its author unless the new one has one), or at the end. Returns its index.
// Markups already placed from the old one are copies in their documents and don't change.
size_t stamps_put(std::vector<Stamp>& stamps, const Stamp& stamp);

// The stamps as an export file's INI: a [hanko] header, then the stamps with each
// snapshot's PDF inside.
void stamps_to_export_ini(const std::vector<Stamp>& stamps, IniFile& file);

// Reads the stamps of an export file's INI. Logs and returns false if it isn't one or has no
// stamps.
bool stamps_from_export_ini(const IniFile& file, std::vector<Stamp>& stamps);

// Writes stamps to an export file at path (STAMPS_EXPORT_EXTENSION): the stamps file's format,
// with each snapshot's PDF inside it, so the one file is complete. Logs and returns false on
// failure.
bool stamps_export(const std::string& path, const std::vector<Stamp>& stamps);

// Reads the stamps of an export file. Their snapshots come from inside it and get files of
// their own when the stamps are next saved. Logs and returns false if it can't be read or has
// no stamps.
bool stamps_import(const std::string& path, std::vector<Stamp>& stamps);

// name, or "name (2)", "name (3)"... if a stamp already has it.
std::string stamps_unique_name(const std::vector<Stamp>& stamps, const std::string& name);

// text with {date}, {time} and {author} filled in for the moment when.
std::string stamp_fill_text(const std::string& text, const Settings& settings, time_t when);

// The stamp's markups as placed at time when, centred on the display point (x, y) of a page:
// placeholders filled in, text measured, subject set to the stamp's name.
void stamp_place(const Stamp& stamp, const Settings& settings, time_t when, size_t page_index,
                 double x, double y, const PdfFont& font, std::vector<Markup>& out);

// A stamp made from markups, moved so their joint top-left corner is the stamp's corner. Text
// equal to the date when in the settings' format becomes {date}, so the stamp stays current.
void stamp_from_markups(const std::string& name, const std::vector<Markup>& markups,
                        const Settings& settings, time_t when, Stamp& stamp);

// A stamp of one ink markup from pen strokes in display points (any origin), e.g. a signature
// drawn on the signature pad. Returns false if there are no points.
bool stamp_from_strokes(const std::string& name, const std::vector<std::vector<Point>>& strokes,
                        Color color, double line_width, Stamp& stamp);

// The stamp's size as it would be placed now, in points (text measured with font).
void stamp_size(const Stamp& stamp, const Settings& settings, const PdfFont& font, double& width,
                double& height);

// Draws the stamp as it would be placed now, for previews, into a transparent bitmap.
void stamp_draw(const Stamp& stamp, const Settings& settings, PdfFont& font,
                double pixels_per_point, Bitmap& bitmap);
