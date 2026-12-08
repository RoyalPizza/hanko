#pragma once

#include "pdf/pdf_document.hpp"

// Cross-reference loading, ISO 32000-1 §7.5.4–7.5.8.

// Reads the xref chain from startxref through every /Prev: classic tables, xref streams, and
// hybrid files (/XRefStm). Fills document.xref, document.trailer, document.last_xref_offset and
// document.last_xref_is_stream. Returns false if the chain is missing or points at wrong offsets.
bool pdf_xref_load(PdfDocument& document);

// Rebuilds document.xref and document.trailer by scanning the whole file for "n g obj" and
// "trailer", for files whose xref is broken. Sets document.repaired. Returns false if no usable
// catalog is found.
bool pdf_xref_rebuild(PdfDocument& document);
