#pragma once

#include "pdf/pdf_document.hpp"
#include "pdf/pdf_object.hpp"

#include <cstdint>
#include <vector>

// Incremental updates, ISO 32000-1 §7.5.6: the original bytes are kept unchanged and the new
// or changed objects, a new xref section and a new trailer are appended after them.

struct PdfUpdateObject
{
    int number = 0;
    int generation = 0;
    PdfObject object; // a STREAM's data goes in object.stream, unencoded or already encoded
};

struct PdfUpdate
{
    std::vector<PdfUpdateObject> objects;
    int next_number = 0;
};

// Starts an update for document. New object numbers continue after the file's highest.
void pdf_update_init(const PdfDocument& document, PdfUpdate& update);

// Adds a new object and returns its object number (generation 0).
int pdf_update_add(PdfUpdate& update, const PdfObject& object);

// Replaces existing object number with object.
void pdf_update_replace(PdfUpdate& update, int number, int generation, const PdfObject& object);

// Builds the updated file: document's original bytes followed by the update. Uses an xref stream
// if the file's newest xref section is one, a classic xref table otherwise. Logs and returns false
// for files we can't safely append to (encrypted, or with a rebuilt xref).
bool pdf_update_write(const PdfDocument& document, const PdfUpdate& update,
                      std::vector<uint8_t>& out);
