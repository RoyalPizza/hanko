#pragma once

#include "pdf/pdf_header.hpp"
#include "pdf/pdf_object.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// An open PDF file: cross-reference table, object cache, page list. ISO 32000-1 §7.5, §7.7.

enum class PdfXrefType
{
    FREE,
    OFFSET,     // object at a byte offset in the file
    COMPRESSED, // object inside an object stream (§7.5.7)
};

struct PdfXrefEntry
{
    PdfXrefType type = PdfXrefType::FREE;
    size_t offset = 0;     // OFFSET
    int generation = 0;    // OFFSET
    int stream_number = 0; // COMPRESSED: object number of the object stream
    int stream_index = 0;  // COMPRESSED: index inside the object stream
};

enum class PdfLoadState : uint8_t
{
    NOT_LOADED,
    LOADING,
    LOADED,
    FAILED,
};

// A page with its inherited attributes resolved (§7.7.3.4).
struct PdfPage
{
    int number = 0;
    int generation = 0;
    std::array<double, 4> media_box = {}; // x0 y0 x1 y1, normalised so x0 < x1, y0 < y1
    std::array<double, 4> crop_box = {};
    int rotate = 0; // 0, 90, 180 or 270
    PdfObject resources;
};

struct PdfDocument
{
    std::vector<uint8_t> data;
    PdfVersion version;
    std::vector<PdfXrefEntry> xref; // indexed by object number
    PdfObject trailer;
    size_t last_xref_offset = 0;      // startxref of the newest xref section
    bool last_xref_is_stream = false; // newest xref section is an xref stream
    bool repaired = false;            // xref was broken and rebuilt by scanning
    bool encrypted = false;
    // Cache by object number. Maps, not vectors: only objects actually used take memory, and
    // their addresses stay stable as more are loaded.
    std::unordered_map<int, PdfObject> objects;
    std::unordered_map<int, PdfLoadState> object_states;
    bool cache_ready = false; // false while the xref is still being read
    std::unordered_map<int, std::vector<uint8_t>> object_streams; // decoded /ObjStm data
    std::vector<PdfPage> pages;
};

// Reads and opens a PDF file. path is UTF-8. Logs and returns false if it can't be opened.
bool pdf_document_open(const std::string& path, PdfDocument& document);

// Opens a PDF whose bytes are already in document.data.
bool pdf_document_load(PdfDocument& document);

// Object by number, loaded on first use. Missing, free, or broken objects give a null object.
// The pointer stays valid as long as document does.
const PdfObject* pdf_document_get(PdfDocument& document, int number);

// Follows object if it is a reference. nullptr and unresolvable references give a null object.
const PdfObject* pdf_resolve(PdfDocument& document, const PdfObject* object);

// pdf_dict_get followed by pdf_resolve. Never nullptr; missing keys give a null object.
const PdfObject* pdf_dictionary_get_resolved(PdfDocument& document, const PdfObject& dictionary,
                                             std::string_view key);

// True if object is the shared null object returned for missing things.
bool pdf_is_null(const PdfObject* object);

// Decodes a stream's data through its /Filter chain. Logs and returns false if a filter is
// unsupported or the data can't be decoded; damaged data that partly decodes is accepted with
// a warning.
bool pdf_document_decode_stream(PdfDocument& document, const PdfObject& stream,
                                std::vector<uint8_t>& out);

// Reads the stream data of an indirect object whose "stream" keyword ends at stream_start,
// using /Length and falling back to searching for "endstream".
void pdf_document_read_stream_data(PdfDocument& document, size_t stream_start, PdfObject& stream);

// Empties the object cache and sizes it to the xref. Needed whenever document.xref changes.
void pdf_document_reset_cache(PdfDocument& document);
