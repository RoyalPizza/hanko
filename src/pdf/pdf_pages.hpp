#pragma once

#include "pdf/pdf_document.hpp"
#include "pdf/pdf_writer.hpp"

#include <cstddef>

// Blank pages added to a document. A page is first inserted in memory (document.pages, marked
// inserted, no object yet) so it can be shown and marked up before saving; pdf_pages_write then
// adds it to the file in the incremental update: a new page object (ISO 32000-1 §7.7.3.3), put
// in its parent's /Kids, with /Count set on the parent and every node above it (§7.7.3.2) to
// the pages under it, along the path the tree was read by (not its /Parent keys).
// Existing objects are only replaced by new versions in the update, never changed in place.

// Inserts a blank page after the page at index after, with its size, crop box, rotation and
// /UserUnit.
// Returns the new page's index, or -1 if after isn't a page.
int pdf_pages_insert_blank(PdfDocument& document, size_t after);

// True if any page was inserted in memory and isn't in the file yet.
bool pdf_pages_any_inserted(const PdfDocument& document);

// Writes the inserted pages into update and gives each its object number in document.pages
// (markups placed on them refer to it). Logs and returns false if the page tree can't take
// them (its root isn't an object, a parent's /Kids can't be read, or part of the tree was
// skipped when it was read).
bool pdf_pages_write(PdfDocument& document, PdfUpdate& update);
