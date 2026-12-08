#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// PDF object model, ISO 32000-1 §7.3.

enum class PdfType
{
    NULL_VALUE,
    BOOL,
    INT,
    REAL,
    STRING,
    NAME,
    ARRAY,
    DICTIONARY,
    STREAM,
    REFERENCE,
};

// One PDF object. Only the members for its type are used.
// DICT and STREAM keep keys and values as parallel arrays: keys[i] belongs to items[i].
struct PdfObject
{
    PdfType type = PdfType::NULL_VALUE;
    bool boolean = false;
    int64_t integer = 0;
    double real = 0.0;
    int reference_number = 0;
    int reference_generation = 0;
    std::string text;              // STRING bytes, or NAME without the slash
    std::vector<std::string> keys; // DICT, STREAM
    std::vector<PdfObject> items;  // ARRAY elements, DICT/STREAM values
    std::vector<uint8_t> stream;   // STREAM data as stored in the file (still encoded)
};

PdfObject pdf_make_null();
PdfObject pdf_make_bool(bool value);
PdfObject pdf_make_int(int64_t value);
PdfObject pdf_make_real(double value);
PdfObject pdf_make_string(std::string_view bytes);
PdfObject pdf_make_name(std::string_view name);
PdfObject pdf_make_array();
PdfObject pdf_make_dictionary();
PdfObject pdf_make_reference(int number, int generation);

// Value for key in a DICT or STREAM, without resolving references. nullptr if missing or if
// dictionary isn't a DICTIONARY or STREAM.
const PdfObject* pdf_dictionary_get(const PdfObject& dictionary, std::string_view key);

// Sets key to value, replacing an existing entry.
void pdf_dictionary_set(PdfObject& dictionary, std::string_view key, const PdfObject& value);

// Removes key if present.
void pdf_dictionary_remove(PdfObject& dictionary, std::string_view key);

// True if object is a NAME equal to name.
bool pdf_is_name(const PdfObject* object, std::string_view name);

// Reads an INT or REAL as a double. Returns false for other types or nullptr.
bool pdf_get_number(const PdfObject* object, double& out);

// Reads an INT. Returns false for other types or nullptr.
bool pdf_get_int(const PdfObject* object, int64_t& out);

// Type name for messages, e.g. "dict".
const char* pdf_type_name(PdfType type);
