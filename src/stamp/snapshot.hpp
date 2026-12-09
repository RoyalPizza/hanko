#pragma once

#include "pdf/pdf_document.hpp"
#include "pdf/pdf_object.hpp"
#include "pdf/pdf_writer.hpp"
#include "render/bitmap.hpp"

#include <cstdint>
#include <vector>

// Snapshots: part of a page copied as vector content (its drawing, text and fonts, no
// markups), kept as a small PDF of its own and placed as a rubber stamp annotation. The snapshot
// PDF has one page the size of the box: a white background, then the copied content as a form
// XObject named /Snap, clipped to the box.

// Copies the part of a page inside a box (display points: as the page is shown, origin at the
// top-left, y down, after /Rotate) into a new snapshot PDF in out. Logs and returns false if
// the page can't be read.
bool snapshot_capture(PdfDocument& document, size_t page_index, double x, double y, double width,
                      double height, std::vector<uint8_t>& out);

// The snapshot's size in points (its page's size). Returns false if data isn't a snapshot.
bool snapshot_size(const std::vector<uint8_t>& data, double& width, double& height);

// The snapshot as a form XObject for an appearance stream, BBox [0 0 width height], its
// resources copied into update. Returns false if data isn't a snapshot.
bool snapshot_to_form(const std::vector<uint8_t>& data, PdfUpdate& update, PdfObject& form);

// Renders the snapshot stretched to width x height pixels.
bool snapshot_draw(const std::vector<uint8_t>& data, int width, int height, Bitmap& bitmap);
