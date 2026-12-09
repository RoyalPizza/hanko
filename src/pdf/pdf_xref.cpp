#include "pdf/pdf_xref.hpp"

#include "log.hpp"
#include "pdf/pdf_lexer.hpp"
#include "pdf/pdf_parser.hpp"

#include <algorithm>
#include <cstring>

constexpr size_t STARTXREF_SEARCH_LEN = 2048;
constexpr int64_t MAX_OBJECTS = 10000000;
// Object numbers above the file size are ignored (no real file has more objects than bytes),
// so a bad number can't make us allocate a huge table. Small files still get this much room.
constexpr int64_t MIN_OBJECT_LIMIT = 65536;

// Which section set an xref entry. Newer sections are read first and win, except that a free
// entry in a hybrid file's table may be replaced by its /XRefStm (§7.5.8.4).
constexpr uint8_t ENTRY_UNSET = 0;
constexpr uint8_t ENTRY_SET = 1;
constexpr uint8_t ENTRY_FREE_IN_TABLE = 2;
constexpr int MAX_SECTIONS = 1000;
constexpr int XREF_FIELDS = 3;
constexpr int64_t MAX_FIELD_WIDTH = 8;

static bool find_startxref(const PdfDocument& document, size_t& offset);
static bool read_section(PdfDocument& document, size_t offset, std::vector<uint8_t>& assigned,
                         PdfObject& trailer, bool& is_stream);
static bool read_table(PdfDocument& document, PdfLexer& lexer, std::vector<uint8_t>& assigned,
                       PdfObject& trailer);
static bool read_stream(PdfDocument& document, size_t offset, std::vector<uint8_t>& assigned,
                        PdfObject& trailer);
static void set_entry(PdfDocument& document, std::vector<uint8_t>& assigned, int64_t number,
                      const PdfXrefEntry& entry, uint8_t state);
static void finish_section(std::vector<uint8_t>& assigned);
static int64_t object_limit(const PdfDocument& document);
static bool fix_bad_offsets(PdfDocument& document);
static void merge_trailer(PdfObject& trailer, const PdfObject& older);
static void scan_objects(const std::vector<uint8_t>& bytes, int64_t limit,
                         std::vector<PdfXrefEntry>& xref);
static void scan_trailers(PdfDocument& document);
static void scan_object_streams(PdfDocument& document);
static bool find_catalog(PdfDocument& document);

bool pdf_xref_load(PdfDocument& document)
{
    document.xref.clear();
    document.trailer = PdfObject{};
    document.cache_ready = false;

    size_t offset = 0;
    if (!find_startxref(document, offset))
    {
        return false;
    }

    std::vector<uint8_t> assigned;
    std::vector<size_t> visited;
    bool newest = true;

    while ((int)visited.size() < MAX_SECTIONS)
    {
        if (std::find(visited.begin(), visited.end(), offset) != visited.end())
        {
            log_warning("xref /Prev chain loops back to offset %zu", offset);
            break;
        }
        visited.push_back(offset);

        PdfObject trailer;
        bool is_stream = false;
        if (!read_section(document, offset, assigned, trailer, is_stream))
        {
            return false;
        }

        if (newest)
        {
            document.trailer = trailer;
            document.last_xref_offset = offset;
            document.last_xref_is_stream = is_stream;
            newest = false;
        }
        else
        {
            merge_trailer(document.trailer, trailer);
        }

        // Hybrid files (§7.5.8.4): a classic table whose trailer points at an xref stream
        // holding the compressed objects. Its entries come right after this section's.
        int64_t xref_stream_offset = 0;
        if (!is_stream &&
            pdf_get_int(pdf_dictionary_get(trailer, "XRefStm"), xref_stream_offset) &&
            xref_stream_offset > 0 && (size_t)xref_stream_offset < document.data.size())
        {
            PdfObject stream_trailer;
            if (!read_stream(document, (size_t)xref_stream_offset, assigned, stream_trailer))
            {
                log_warning("can't read the /XRefStm xref stream at %lld", xref_stream_offset);
            }
        }
        finish_section(assigned);

        int64_t previous = 0;
        if (!pdf_get_int(pdf_dictionary_get(trailer, "Prev"), previous) || previous < 0 ||
            (size_t)previous >= document.data.size())
        {
            break;
        }
        offset = (size_t)previous;
    }

    int64_t size = 0;
    if (pdf_get_int(pdf_dictionary_get(document.trailer, "Size"), size) && size > 0 &&
        size <= object_limit(document) && (size_t)size > document.xref.size())
    {
        document.xref.resize((size_t)size);
    }

    if (pdf_dictionary_get(document.trailer, "Root") == nullptr)
    {
        log_warning("trailer has no /Root");
        return false;
    }

    return fix_bad_offsets(document);
}

bool pdf_xref_rebuild(PdfDocument& document)
{
    document.xref.clear();
    document.trailer = pdf_make_dictionary();
    document.last_xref_offset = 0;
    document.last_xref_is_stream = false;
    document.repaired = true;
    document.cache_ready = false;

    scan_objects(document.data, object_limit(document), document.xref);
    scan_trailers(document);
    pdf_document_reset_cache(document);

    scan_object_streams(document);
    pdf_document_reset_cache(document);

    if (pdf_dictionary_get(document.trailer, "Root") == nullptr && !find_catalog(document))
    {
        return false;
    }

    pdf_document_reset_cache(document);
    return true;
}

// §7.5.5: the file ends with "startxref", the offset, and "%%EOF".
static bool find_startxref(const PdfDocument& document, size_t& offset)
{
    const char* keyword = "startxref";
    size_t keyword_len = strlen(keyword);
    size_t size = document.data.size();
    if (size < keyword_len)
    {
        return false;
    }

    size_t lowest = size > STARTXREF_SEARCH_LEN ? size - STARTXREF_SEARCH_LEN : 0;
    for (size_t position = size - keyword_len + 1; position-- > lowest;)
    {
        if (memcmp(&document.data[position], keyword, keyword_len) != 0)
        {
            continue;
        }

        PdfLexer lexer;
        pdf_lexer_init(lexer, document.data.data(), size, position + keyword_len);
        PdfToken token;
        if (!pdf_lexer_next(lexer, token) || token.type != PdfTokenType::INTEGER ||
            token.integer <= 0 || (size_t)token.integer >= size)
        {
            return false;
        }

        offset = (size_t)token.integer;
        return true;
    }

    return false;
}

static bool read_section(PdfDocument& document, size_t offset, std::vector<uint8_t>& assigned,
                         PdfObject& trailer, bool& is_stream)
{
    PdfLexer lexer;
    pdf_lexer_init(lexer, document.data.data(), document.data.size(), offset);
    PdfToken token;
    if (!pdf_lexer_next(lexer, token))
    {
        return false;
    }

    if (pdf_token_is_keyword(token, "xref"))
    {
        is_stream = false;
        return read_table(document, lexer, assigned, trailer);
    }

    if (token.type == PdfTokenType::INTEGER)
    {
        is_stream = true;
        return read_stream(document, offset, assigned, trailer);
    }

    return false;
}

// §7.5.4: subsections of "start count" followed by count entries "offset gen n|f".
static bool read_table(PdfDocument& document, PdfLexer& lexer, std::vector<uint8_t>& assigned,
                       PdfObject& trailer)
{
    PdfToken token;
    while (pdf_lexer_next(lexer, token))
    {
        if (pdf_token_is_keyword(token, "trailer"))
        {
            return pdf_parse_object(lexer, trailer) && trailer.type == PdfType::DICTIONARY;
        }

        PdfToken count_token;
        if (token.type != PdfTokenType::INTEGER || !pdf_lexer_next(lexer, count_token) ||
            count_token.type != PdfTokenType::INTEGER)
        {
            return false;
        }

        int64_t start = token.integer;
        int64_t count = count_token.integer;
        if (start < 0 || count < 0 || start > MAX_OBJECTS || count > MAX_OBJECTS - start)
        {
            return false;
        }

        for (int64_t i = 0; i < count; i++)
        {
            PdfToken offset_token;
            PdfToken generation_token;
            PdfToken kind_token;
            if (!pdf_lexer_next(lexer, offset_token) ||
                offset_token.type != PdfTokenType::INTEGER ||
                !pdf_lexer_next(lexer, generation_token) ||
                generation_token.type != PdfTokenType::INTEGER ||
                !pdf_lexer_next(lexer, kind_token) || kind_token.type != PdfTokenType::KEYWORD)
            {
                return false;
            }

            PdfXrefEntry entry;
            uint8_t state = ENTRY_FREE_IN_TABLE;
            if (kind_token.text == "n")
            {
                entry.type = PdfXrefType::OFFSET;
                entry.offset = (size_t)(offset_token.integer < 0 ? 0 : offset_token.integer);
                entry.generation = (int)generation_token.integer;
                state = ENTRY_SET;
            }
            else if (kind_token.text != "f")
            {
                return false;
            }
            set_entry(document, assigned, start + i, entry, state);
        }
    }

    return false;
}

// §7.5.8: a stream object whose data is a binary table. /W gives the byte width of each of
// the three fields, /Index lists the object number ranges covered.
static bool read_stream(PdfDocument& document, size_t offset, std::vector<uint8_t>& assigned,
                        PdfObject& trailer)
{
    PdfLexer lexer;
    pdf_lexer_init(lexer, document.data.data(), document.data.size(), offset);
    int number = 0;
    int generation = 0;
    size_t stream_start = 0;
    if (!pdf_parse_indirect(lexer, number, generation, trailer, stream_start) ||
        trailer.type != PdfType::STREAM ||
        !pdf_is_name(pdf_dictionary_get(trailer, "Type"), "XRef"))
    {
        return false;
    }

    pdf_document_read_stream_data(document, stream_start, trailer);
    std::vector<uint8_t> table;
    if (!pdf_document_decode_stream(document, trailer, table))
    {
        return false;
    }

    const PdfObject* widths = pdf_dictionary_get(trailer, "W");
    if (widths == nullptr || widths->type != PdfType::ARRAY || widths->items.size() < XREF_FIELDS)
    {
        return false;
    }

    int64_t width[XREF_FIELDS] = {};
    for (int i = 0; i < XREF_FIELDS; i++)
    {
        if (!pdf_get_int(&widths->items[(size_t)i], width[i]) || width[i] < 0 ||
            width[i] > MAX_FIELD_WIDTH)
        {
            return false;
        }
    }
    size_t row_len = (size_t)(width[0] + width[1] + width[2]);
    if (row_len == 0)
    {
        return false;
    }

    int64_t size = 0;
    pdf_get_int(pdf_dictionary_get(trailer, "Size"), size);

    std::vector<int64_t> ranges;
    const PdfObject* index = pdf_dictionary_get(trailer, "Index");
    if (index != nullptr && index->type == PdfType::ARRAY)
    {
        for (const PdfObject& item : index->items)
        {
            int64_t value = 0;
            if (!pdf_get_int(&item, value))
            {
                return false;
            }
            ranges.push_back(value);
        }
    }
    else
    {
        ranges.push_back(0);
        ranges.push_back(size);
    }

    size_t position = 0;
    for (size_t r = 0; r + 1 < ranges.size(); r += 2)
    {
        int64_t start = ranges[r];
        int64_t count = ranges[r + 1];
        if (start < 0 || count < 0 || start > MAX_OBJECTS || count > MAX_OBJECTS - start)
        {
            return false;
        }

        for (int64_t i = 0; i < count && position + row_len <= table.size(); i++)
        {
            uint64_t field[XREF_FIELDS] = {};
            for (int f = 0; f < XREF_FIELDS; f++)
            {
                for (int64_t b = 0; b < width[f]; b++)
                {
                    field[f] = (field[f] << 8) | table[position++];
                }
            }

            // A zero-width type field means type 1.
            uint64_t type = width[0] == 0 ? 1 : field[0];
            PdfXrefEntry entry;
            if (type == 1)
            {
                entry.type = PdfXrefType::OFFSET;
                entry.offset = (size_t)field[1];
                entry.generation = (int)field[2];
            }
            else if (type == 2)
            {
                entry.type = PdfXrefType::COMPRESSED;
                entry.stream_number = (int)field[1];
                entry.stream_index = (int)field[2];
            }
            else if (type != 0)
            {
                // Unknown types are reserved: treat as a reference to null, i.e. free.
                continue;
            }
            set_entry(document, assigned, start + i, entry, ENTRY_SET);
        }
    }

    return true;
}

// Newer sections are read first, so an entry already set wins. Numbers above the limit are
// ignored.
static void set_entry(PdfDocument& document, std::vector<uint8_t>& assigned, int64_t number,
                      const PdfXrefEntry& entry, uint8_t state)
{
    if (number < 0 || number >= object_limit(document))
    {
        return;
    }

    size_t index = (size_t)number;
    if (index >= document.xref.size())
    {
        document.xref.resize(index + 1);
    }
    if (index >= assigned.size())
    {
        assigned.resize(index + 1, ENTRY_UNSET);
    }

    if (assigned[index] == ENTRY_SET)
    {
        return;
    }

    document.xref[index] = entry;
    assigned[index] = state;
}

// Free entries from this section's table can no longer be replaced by older sections.
static void finish_section(std::vector<uint8_t>& assigned)
{
    for (uint8_t& state : assigned)
    {
        if (state == ENTRY_FREE_IN_TABLE)
        {
            state = ENTRY_SET;
        }
    }
}

static int64_t object_limit(const PdfDocument& document)
{
    int64_t limit = (int64_t)document.data.size();
    if (limit < MIN_OBJECT_LIMIT)
    {
        limit = MIN_OBJECT_LIMIT;
    }
    return limit < MAX_OBJECTS ? limit : MAX_OBJECTS;
}

// Keys the newest trailer is missing are taken from older ones.
static void merge_trailer(PdfObject& trailer, const PdfObject& older)
{
    const char* keys[] = { "Root", "Info", "ID", "Encrypt" };
    for (const char* key : keys)
    {
        const PdfObject* value = pdf_dictionary_get(older, key);
        if (value != nullptr && pdf_dictionary_get(trailer, key) == nullptr)
        {
            pdf_dictionary_set(trailer, key, *value);
        }
    }
}

// Broken writers produce xref tables with shifted or stale offsets. Every offset must point at
// "number generation obj". A few bad entries are fixed by scanning the file for those objects;
// if most are bad, returns false so the caller rebuilds the whole table.
static bool fix_bad_offsets(PdfDocument& document)
{
    std::vector<size_t> bad;
    size_t checked = 0;
    for (size_t number = 1; number < document.xref.size(); number++)
    {
        const PdfXrefEntry& entry = document.xref[number];
        if (entry.type != PdfXrefType::OFFSET)
        {
            continue;
        }
        checked++;

        PdfLexer lexer;
        pdf_lexer_init(lexer, document.data.data(), document.data.size(), entry.offset);
        int found_number = 0;
        int found_generation = 0;
        if (entry.offset >= document.data.size() ||
            !pdf_parse_indirect_header(lexer, found_number, found_generation) ||
            found_number != (int)number)
        {
            bad.push_back(number);
        }
    }

    if (bad.empty())
    {
        return true;
    }

    if (bad.size() * 2 > checked)
    {
        log_warning("%zu of %zu xref entries point at the wrong place", bad.size(), checked);
        return false;
    }

    std::vector<PdfXrefEntry> scanned;
    scan_objects(document.data, object_limit(document), scanned);
    for (size_t number : bad)
    {
        bool found = number < scanned.size() && scanned[number].type == PdfXrefType::OFFSET;
        document.xref[number] = found ? scanned[number] : PdfXrefEntry{};
    }
    log_warning("%zu xref entries pointed at the wrong place; found them by scanning", bad.size());
    return true;
}

// Finds every "number generation obj" in the file. Later definitions of the same number win,
// like an incremental update would.
static void scan_objects(const std::vector<uint8_t>& bytes, int64_t limit,
                         std::vector<PdfXrefEntry>& xref)
{
    const uint8_t* data = bytes.data();
    size_t size = bytes.size();

    for (size_t position = 0; position + 3 <= size; position++)
    {
        if (data[position] != 'o' || data[position + 1] != 'b' || data[position + 2] != 'j')
        {
            continue;
        }
        if (position + 3 < size && !pdf_is_whitespace(data[position + 3]) &&
            !pdf_is_delimiter(data[position + 3]))
        {
            continue;
        }

        // Walk back over: whitespace, generation digits, whitespace, number digits.
        size_t p = position;
        while (p > 0 && pdf_is_whitespace(data[p - 1]))
        {
            p--;
        }
        size_t generation_end = p;
        while (p > 0 && data[p - 1] >= '0' && data[p - 1] <= '9')
        {
            p--;
        }
        if (p == generation_end || p == 0 || !pdf_is_whitespace(data[p - 1]))
        {
            continue;
        }
        while (p > 0 && pdf_is_whitespace(data[p - 1]))
        {
            p--;
        }
        size_t number_end = p;
        while (p > 0 && data[p - 1] >= '0' && data[p - 1] <= '9')
        {
            p--;
        }
        if (p == number_end ||
            (p > 0 && !pdf_is_whitespace(data[p - 1]) && !pdf_is_delimiter(data[p - 1])))
        {
            continue;
        }

        PdfLexer lexer;
        pdf_lexer_init(lexer, data, size, p);
        int number = 0;
        int generation = 0;
        if (!pdf_parse_indirect_header(lexer, number, generation) || number >= limit)
        {
            continue;
        }

        if ((size_t)number >= xref.size())
        {
            xref.resize((size_t)number + 1);
        }
        PdfXrefEntry& entry = xref[(size_t)number];
        entry.type = PdfXrefType::OFFSET;
        entry.offset = p;
        entry.generation = generation;
    }
}

// Uses every "trailer" dictionary in the file, later ones winning.
static void scan_trailers(PdfDocument& document)
{
    const char* keyword = "trailer";
    size_t keyword_len = strlen(keyword);
    for (size_t position = 0; position + keyword_len <= document.data.size(); position++)
    {
        if (memcmp(&document.data[position], keyword, keyword_len) != 0)
        {
            continue;
        }

        PdfLexer lexer;
        pdf_lexer_init(lexer, document.data.data(), document.data.size(), position + keyword_len);
        PdfObject trailer;
        if (!pdf_parse_object(lexer, trailer) || trailer.type != PdfType::DICTIONARY)
        {
            continue;
        }

        for (size_t i = 0; i < trailer.keys.size(); i++)
        {
            pdf_dictionary_set(document.trailer, trailer.keys[i], trailer.items[i]);
        }
    }

    pdf_dictionary_remove(document.trailer, "Prev");
    pdf_dictionary_remove(document.trailer, "XRefStm");
}

// Objects inside object streams have no "obj" keyword to scan for, so read each object
// stream's header and add entries for the objects it holds.
static void scan_object_streams(PdfDocument& document)
{
    size_t scanned_count = document.xref.size();
    for (size_t stream_number = 1; stream_number < scanned_count; stream_number++)
    {
        if (document.xref[stream_number].type != PdfXrefType::OFFSET)
        {
            continue;
        }

        const PdfObject* stream = pdf_document_get(document, (int)stream_number);
        if (stream->type != PdfType::STREAM ||
            !pdf_is_name(pdf_dictionary_get(*stream, "Type"), "ObjStm"))
        {
            continue;
        }

        std::vector<uint8_t> decoded;
        int64_t count = 0;
        if (!pdf_get_int(pdf_dictionary_get(*stream, "N"), count) ||
            !pdf_document_decode_stream(document, *stream, decoded))
        {
            continue;
        }

        PdfLexer lexer;
        pdf_lexer_init(lexer, decoded.data(), decoded.size(), 0);
        for (int64_t i = 0; i < count; i++)
        {
            PdfToken number_token;
            PdfToken offset_token;
            if (!pdf_lexer_next(lexer, number_token) ||
                number_token.type != PdfTokenType::INTEGER ||
                !pdf_lexer_next(lexer, offset_token) ||
                offset_token.type != PdfTokenType::INTEGER || number_token.integer <= 0 ||
                number_token.integer >= object_limit(document))
            {
                break;
            }

            size_t number = (size_t)number_token.integer;
            if (number >= document.xref.size())
            {
                document.xref.resize(number + 1);
            }
            if (document.xref[number].type != PdfXrefType::FREE)
            {
                continue;
            }
            document.xref[number].type = PdfXrefType::COMPRESSED;
            document.xref[number].stream_number = (int)stream_number;
            document.xref[number].stream_index = (int)i;
        }
    }
}

// Last resort when no trailer names the catalog: an xref stream dictionary carries the
// trailer keys, otherwise look for the /Type /Catalog object itself.
static bool find_catalog(PdfDocument& document)
{
    for (size_t number = 1; number < document.xref.size(); number++)
    {
        const PdfObject* object = pdf_document_get(document, (int)number);
        if (object->type == PdfType::STREAM &&
            pdf_is_name(pdf_dictionary_get(*object, "Type"), "XRef") &&
            pdf_dictionary_get(*object, "Root") != nullptr)
        {
            merge_trailer(document.trailer, *object);
        }
    }
    if (pdf_dictionary_get(document.trailer, "Root") != nullptr)
    {
        return true;
    }

    for (size_t number = 1; number < document.xref.size(); number++)
    {
        const PdfObject* object = pdf_document_get(document, (int)number);
        if (object->type == PdfType::DICTIONARY &&
            pdf_is_name(pdf_dictionary_get(*object, "Type"), "Catalog"))
        {
            pdf_dictionary_set(document.trailer, "Root",
                               pdf_make_reference((int)number, document.xref[number].generation));
            return true;
        }
    }

    return false;
}
