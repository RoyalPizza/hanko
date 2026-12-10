#include "pdf/pdf_document.hpp"

#include "file.hpp"
#include "log.hpp"
#include "pdf/pdf_filter.hpp"
#include "pdf/pdf_lexer.hpp"
#include "pdf/pdf_parser.hpp"
#include "pdf/pdf_xref.hpp"

#include <algorithm>
#include <cstring>

constexpr int MAX_REFERENCE_CHAIN = 32;
// Loading one object can load others (a stream's indirect /Length, an object stream, its
// /Filter...), each of which can load more. Deeper than this is a crafted chain: give up on it
// rather than overflow the stack.
constexpr int MAX_LOAD_DEPTH = 32;
constexpr int MAX_PAGE_DEPTH = 64;
constexpr size_t MAX_FILTERS = 8;
constexpr std::array<double, 4> DEFAULT_MEDIA_BOX = { 0.0, 0.0, 612.0, 792.0 }; // US Letter

// Returned for anything missing, so callers never get nullptr.
static const PdfObject NULL_OBJECT;

// Attributes a page inherits from its ancestors in the page tree (§7.7.3.4).
struct PageInheritance
{
    const PdfObject* resources = nullptr;
    const PdfObject* media_box = nullptr;
    const PdfObject* crop_box = nullptr;
    const PdfObject* rotate = nullptr;
};

static bool load_structure(PdfDocument& document);
static bool load_object_at_offset(PdfDocument& document, int number, const PdfXrefEntry& entry,
                                  PdfObject& out);
static bool load_compressed_object(PdfDocument& document, int number, const PdfXrefEntry& entry,
                                   PdfObject& out);
static const std::vector<uint8_t>* load_object_stream(PdfDocument& document, int stream_number);
static void collect_pages(PdfDocument& document, const PdfObject& node, PageInheritance inherited,
                          int depth, std::vector<uint8_t>& visited, std::vector<PdfNode>& path);
static void add_page(PdfDocument& document, int number, int generation, const PdfObject& node,
                     const PageInheritance& inherited, const std::vector<PdfNode>& path);
static bool read_box(PdfDocument& document, const PdfObject* object, std::array<double, 4>& box);
static size_t find_keyword(const std::vector<uint8_t>& data, size_t start, const char* keyword);
static bool matches_at(const std::vector<uint8_t>& data, size_t position, const char* keyword);

bool pdf_document_open(const std::string& path, PdfDocument& document)
{
    document = PdfDocument{};
    if (!file_read_all(path, document.data))
    {
        return false;
    }

    return pdf_document_load(document);
}

bool pdf_document_load(PdfDocument& document)
{
    if (!pdf_header_parse(document.data, document.version))
    {
        log_error("not a PDF: no %%PDF- header");
        return false;
    }

    if (pdf_xref_load(document) && load_structure(document))
    {
        return true;
    }

    if (document.encrypted)
    {
        return false;
    }

    log_warning("the file's cross-reference table is damaged; rebuilding it by scanning");
    if (!pdf_xref_rebuild(document) || !load_structure(document))
    {
        if (!document.encrypted)
        {
            log_error("can't find the document structure in this file");
        }
        return false;
    }

    return true;
}

const PdfObject* pdf_document_get(PdfDocument& document, int number)
{
    if (number <= 0 || (size_t)number >= document.xref.size() || !document.cache_ready)
    {
        return &NULL_OBJECT;
    }

    size_t index = (size_t)number;
    switch (document.object_states[number])
    {
        case PdfLoadState::LOADED:
            return &document.objects[number];

        case PdfLoadState::LOADING:
            // A reference cycle (e.g. a stream /Length pointing back at its own stream).
            return &NULL_OBJECT;

        case PdfLoadState::FAILED:
            return &NULL_OBJECT;

        case PdfLoadState::NOT_LOADED:
            break;
    }

    if (document.load_depth >= MAX_LOAD_DEPTH)
    {
        // Not marked FAILED: from a shallower start the object may still load.
        document.depth_limit_hit = true;
        return &NULL_OBJECT;
    }

    document.object_states[number] = PdfLoadState::LOADING;
    const PdfXrefEntry entry = document.xref[index];
    PdfObject object;
    bool ok = false;
    bool outer_limit_hit = document.depth_limit_hit;
    document.depth_limit_hit = false;
    document.load_depth++;
    switch (entry.type)
    {
        case PdfXrefType::FREE:
            ok = false;
            break;

        case PdfXrefType::OFFSET:
            ok = load_object_at_offset(document, number, entry, object);
            break;

        case PdfXrefType::COMPRESSED:
            ok = load_compressed_object(document, number, entry, object);
            break;
    }
    document.load_depth--;
    bool limit_hit = document.depth_limit_hit;
    document.depth_limit_hit = outer_limit_hit || limit_hit;

    if (!ok)
    {
        // Failing only because something it needs was too deep isn't final either.
        document.object_states[number] =
            limit_hit ? PdfLoadState::NOT_LOADED : PdfLoadState::FAILED;
        return &NULL_OBJECT;
    }

    document.objects[number] = std::move(object);
    document.object_states[number] = PdfLoadState::LOADED;
    return &document.objects[number];
}

const PdfObject* pdf_resolve(PdfDocument& document, const PdfObject* object)
{
    for (int i = 0; i < MAX_REFERENCE_CHAIN; i++)
    {
        if (object == nullptr)
        {
            return &NULL_OBJECT;
        }
        if (object->type != PdfType::REFERENCE)
        {
            return object;
        }
        object = pdf_document_get(document, object->reference_number);
    }

    return &NULL_OBJECT;
}

const PdfObject* pdf_dictionary_get_resolved(PdfDocument& document, const PdfObject& dictionary,
                                             std::string_view key)
{
    return pdf_resolve(document, pdf_dictionary_get(dictionary, key));
}

bool pdf_is_null(const PdfObject* object)
{
    return object == nullptr || object->type == PdfType::NULL_VALUE;
}

bool pdf_document_decode_stream(PdfDocument& document, const PdfObject& stream,
                                std::vector<uint8_t>& out)
{
    out = stream.stream;

    const PdfObject* filter = pdf_dictionary_get_resolved(document, stream, "Filter");
    const PdfObject* parameters = pdf_dictionary_get_resolved(document, stream, "DecodeParms");

    std::vector<const PdfObject*> filters;
    std::vector<const PdfObject*> filter_parameters;
    if (filter->type == PdfType::NAME)
    {
        filters.push_back(filter);
        filter_parameters.push_back(parameters->type == PdfType::ARRAY &&
                                            !parameters->items.empty()
                                        ? pdf_resolve(document, &parameters->items[0])
                                        : parameters);
    }
    else if (filter->type == PdfType::ARRAY)
    {
        for (size_t i = 0; i < filter->items.size() && i < MAX_FILTERS; i++)
        {
            filters.push_back(pdf_resolve(document, &filter->items[i]));
            const PdfObject* item_parameters = &NULL_OBJECT;
            if (parameters->type == PdfType::ARRAY && i < parameters->items.size())
            {
                item_parameters = pdf_resolve(document, &parameters->items[i]);
            }
            else if (parameters->type == PdfType::DICTIONARY && i == 0)
            {
                item_parameters = parameters;
            }
            filter_parameters.push_back(item_parameters);
        }
    }

    for (size_t i = 0; i < filters.size(); i++)
    {
        if (filters[i]->type != PdfType::NAME)
        {
            log_error("stream /Filter entry is a %s, not a name", pdf_type_name(filters[i]->type));
            return false;
        }

        const std::string& name = filters[i]->text;
        std::vector<uint8_t> decoded;
        PdfFilterResult result = pdf_filter_apply(name, filter_parameters[i], out, decoded);
        switch (result)
        {
            case PdfFilterResult::OK:
                break;

            case PdfFilterResult::DAMAGED:
                log_warning("stream data is damaged (%s); using what could be decoded",
                            name.c_str());
                break;

            case PdfFilterResult::UNSUPPORTED:
                log_error("unsupported stream filter or parameters: %s", name.c_str());
                return false;

            case PdfFilterResult::FAILED:
                log_error("can't decode stream (%s)", name.c_str());
                return false;
        }
        out = std::move(decoded);
    }

    return true;
}

void pdf_document_read_stream_data(PdfDocument& document, size_t stream_start, PdfObject& stream)
{
    stream.stream.clear();
    size_t size = document.data.size();
    if (stream_start > size)
    {
        return;
    }

    // §7.3.8.2: /Length may be an indirect reference. It is often wrong, so check that
    // "endstream" follows it.
    const PdfObject* length_object = pdf_dictionary_get_resolved(document, stream, "Length");
    int64_t length = -1;
    pdf_get_int(length_object, length);
    if (length >= 0 && (size_t)length <= size - stream_start)
    {
        size_t end = stream_start + (size_t)length;
        size_t after = end;
        while (after < size && pdf_is_whitespace(document.data[after]))
        {
            after++;
        }
        if (matches_at(document.data, after, "endstream"))
        {
            stream.stream.assign(document.data.begin() + (ptrdiff_t)stream_start,
                                 document.data.begin() + (ptrdiff_t)end);
            return;
        }
    }

    if (!document.endstream_offsets_ready)
    {
        for (size_t position = find_keyword(document.data, 0, "endstream"); position < size;
             position = find_keyword(document.data, position + 1, "endstream"))
        {
            document.endstream_offsets.push_back(position);
        }
        document.endstream_offsets_ready = true;
    }
    auto next = std::lower_bound(document.endstream_offsets.begin(),
                                 document.endstream_offsets.end(), stream_start);
    size_t end = next != document.endstream_offsets.end() ? *next : size;
    if (end == size)
    {
        log_warning("stream at offset %zu has no endstream", stream_start);
    }

    // Without an endstream, never past the next object: otherwise each of many such streams
    // holds a copy of the rest of the file. Only once the xref is complete, and only then (an
    // xref offset inside a stream mustn't cut a stream that has its endstream).
    if (document.cache_ready && end == size)
    {
        if (!document.object_offsets_ready)
        {
            for (const PdfXrefEntry& entry : document.xref)
            {
                if (entry.type == PdfXrefType::OFFSET)
                {
                    document.object_offsets.push_back(entry.offset);
                }
            }
            std::sort(document.object_offsets.begin(), document.object_offsets.end());
            document.object_offsets_ready = true;
        }
        auto following = std::upper_bound(document.object_offsets.begin(),
                                          document.object_offsets.end(), stream_start);
        if (following != document.object_offsets.end() && *following < end)
        {
            end = *following;
        }
    }

    // The end-of-line before "endstream" isn't part of the data.
    if (end > stream_start && document.data[end - 1] == '\n')
    {
        end--;
    }
    if (end > stream_start && document.data[end - 1] == '\r')
    {
        end--;
    }

    stream.stream.assign(document.data.begin() + (ptrdiff_t)stream_start,
                         document.data.begin() + (ptrdiff_t)end);
}

void pdf_document_reset_cache(PdfDocument& document)
{
    document.objects.clear();
    document.object_states.clear();
    document.object_streams.clear();
    document.object_stream_offsets.clear();
    document.object_offsets.clear();
    document.object_offsets_ready = false;
    document.endstream_offsets.clear();
    document.endstream_offsets_ready = false;
    document.cache_ready = true;
}

// Encryption check, catalog, page tree.
static bool load_structure(PdfDocument& document)
{
    pdf_document_reset_cache(document);
    document.pages.clear();
    document.page_tree_partial = false;

    if (pdf_dictionary_get(document.trailer, "Encrypt") != nullptr)
    {
        document.encrypted = true;
        log_error("encrypted PDFs aren't supported");
        return false;
    }

    const PdfObject* root = pdf_dictionary_get_resolved(document, document.trailer, "Root");
    if (root->type != PdfType::DICTIONARY)
    {
        log_warning("document catalog (/Root) is missing or not a dictionary");
        return false;
    }

    const PdfObject* pages_reference = pdf_dictionary_get(*root, "Pages");
    const PdfObject* pages = pdf_resolve(document, pages_reference);
    if (pages->type != PdfType::DICTIONARY)
    {
        log_warning("page tree (/Pages) is missing or not a dictionary");
        return false;
    }

    std::vector<uint8_t> visited(document.xref.size(), 0);
    if (pages_reference != nullptr && pages_reference->type == PdfType::REFERENCE &&
        (size_t)pages_reference->reference_number < visited.size())
    {
        visited[(size_t)pages_reference->reference_number] = 1;
    }

    std::vector<PdfNode> path;
    if (pages_reference != nullptr && pages_reference->type == PdfType::REFERENCE)
    {
        path.push_back({ .number = pages_reference->reference_number,
                         .generation = pages_reference->reference_generation });
    }
    collect_pages(document, *pages, PageInheritance{}, 0, visited, path);
    if (document.pages.empty())
    {
        log_warning("the document has no pages");
        return false;
    }

    return true;
}

static bool load_object_at_offset(PdfDocument& document, int number, const PdfXrefEntry& entry,
                                  PdfObject& out)
{
    if (entry.offset >= document.data.size())
    {
        log_warning("object %d: offset %zu is past the end of the file", number, entry.offset);
        return false;
    }

    PdfLexer lexer;
    pdf_lexer_init(lexer, document.data.data(), document.data.size(), entry.offset);
    int found_number = 0;
    int found_generation = 0;
    size_t stream_start = 0;
    if (!pdf_parse_indirect(lexer, found_number, found_generation, out, stream_start))
    {
        log_warning("object %d: can't parse it at offset %zu", number, entry.offset);
        return false;
    }

    if (found_number != number)
    {
        log_warning("object %d: offset %zu holds object %d instead", number, entry.offset,
                    found_number);
        return false;
    }

    if (out.type == PdfType::STREAM)
    {
        pdf_document_read_stream_data(document, stream_start, out);
    }

    return true;
}

// §7.5.7: the object stream starts with N pairs "objnum offset"; offsets are relative to
// /First.
static bool load_compressed_object(PdfDocument& document, int number, const PdfXrefEntry& entry,
                                   PdfObject& out)
{
    const std::vector<uint8_t>* decoded = load_object_stream(document, entry.stream_number);
    if (decoded == nullptr)
    {
        return false;
    }

    const PdfObject* stream = pdf_document_get(document, entry.stream_number);
    int64_t count = 0;
    int64_t first = 0;
    if (!pdf_get_int(pdf_dictionary_get(*stream, "N"), count) ||
        !pdf_get_int(pdf_dictionary_get(*stream, "First"), first) || first < 0 ||
        (size_t)first > decoded->size())
    {
        log_warning("object stream %d: bad /N or /First", entry.stream_number);
        return false;
    }

    PdfLexer lexer;
    auto cached = document.object_stream_offsets.find(entry.stream_number);
    if (cached == document.object_stream_offsets.end())
    {
        // The header: count pairs "number offset".
        PdfDocument::ObjectStreamIndex index;
        pdf_lexer_init(lexer, decoded->data(), decoded->size(), 0);
        for (int64_t i = 0; i < count; i++)
        {
            PdfToken number_token;
            PdfToken offset_token;
            if (!pdf_lexer_next(lexer, number_token) ||
                number_token.type != PdfTokenType::INTEGER ||
                !pdf_lexer_next(lexer, offset_token) || offset_token.type != PdfTokenType::INTEGER)
            {
                break;
            }
            index.pairs.push_back({ number_token.integer, offset_token.integer });
            index.offsets.emplace(number_token.integer, offset_token.integer); // first one wins
        }
        cached =
            document.object_stream_offsets.emplace(entry.stream_number, std::move(index)).first;
    }

    // Use the index from the xref, but fall back to the number if they disagree.
    const PdfDocument::ObjectStreamIndex& index = cached->second;
    int64_t found_offset = -1;
    if (entry.stream_index >= 0 && (size_t)entry.stream_index < index.pairs.size() &&
        index.pairs[(size_t)entry.stream_index].first == number)
    {
        found_offset = index.pairs[(size_t)entry.stream_index].second;
    }
    else
    {
        auto found = index.offsets.find(number);
        found_offset = found != index.offsets.end() ? found->second : -1;
    }

    if (found_offset < 0 || (size_t)(first + found_offset) >= decoded->size())
    {
        log_warning("object %d: not found in object stream %d", number, entry.stream_number);
        return false;
    }

    pdf_lexer_init(lexer, decoded->data(), decoded->size(), (size_t)(first + found_offset));
    if (!pdf_parse_object(lexer, out))
    {
        log_warning("object %d: can't parse it in object stream %d", number, entry.stream_number);
        return false;
    }

    return true;
}

static const std::vector<uint8_t>* load_object_stream(PdfDocument& document, int stream_number)
{
    auto cached = document.object_streams.find(stream_number);
    if (cached != document.object_streams.end())
    {
        return &cached->second;
    }

    if (stream_number <= 0 || (size_t)stream_number >= document.xref.size() ||
        document.xref[(size_t)stream_number].type != PdfXrefType::OFFSET)
    {
        log_warning("object stream %d doesn't exist", stream_number);
        return nullptr;
    }

    const PdfObject* stream = pdf_document_get(document, stream_number);
    if (stream->type != PdfType::STREAM)
    {
        log_warning("object stream %d isn't a stream", stream_number);
        return nullptr;
    }

    std::vector<uint8_t> decoded;
    if (!pdf_document_decode_stream(document, *stream, decoded))
    {
        return nullptr;
    }

    document.object_streams[stream_number] = std::move(decoded);
    return &document.object_streams[stream_number];
}

// path: the nodes from the root down to node (node last), for each page's ancestors.
static void collect_pages(PdfDocument& document, const PdfObject& node, PageInheritance inherited,
                          int depth, std::vector<uint8_t>& visited, std::vector<PdfNode>& path)
{
    if (depth > MAX_PAGE_DEPTH)
    {
        log_warning("page tree is too deep; ignoring the rest");
        document.page_tree_partial = true;
        return;
    }

    const PdfObject* value = pdf_dictionary_get(node, "Resources");
    if (value != nullptr)
    {
        inherited.resources = pdf_resolve(document, value);
    }
    value = pdf_dictionary_get(node, "MediaBox");
    if (value != nullptr)
    {
        inherited.media_box = pdf_resolve(document, value);
    }
    value = pdf_dictionary_get(node, "CropBox");
    if (value != nullptr)
    {
        inherited.crop_box = pdf_resolve(document, value);
    }
    value = pdf_dictionary_get(node, "Rotate");
    if (value != nullptr)
    {
        inherited.rotate = pdf_resolve(document, value);
    }

    const PdfObject* kids = pdf_dictionary_get_resolved(document, node, "Kids");
    if (kids->type != PdfType::ARRAY)
    {
        return;
    }

    for (const PdfObject& kid : kids->items)
    {
        if (kid.type != PdfType::REFERENCE || (size_t)kid.reference_number >= visited.size())
        {
            continue;
        }
        if (visited[(size_t)kid.reference_number] != 0)
        {
            log_warning("page tree visits object %d twice; skipping it", kid.reference_number);
            document.page_tree_partial = true;
            continue;
        }
        visited[(size_t)kid.reference_number] = 1;

        const PdfObject* child = pdf_document_get(document, kid.reference_number);
        if (child->type != PdfType::DICTIONARY)
        {
            continue;
        }

        bool is_tree_node = pdf_is_name(pdf_dictionary_get(*child, "Type"), "Pages") ||
                            (!pdf_is_name(pdf_dictionary_get(*child, "Type"), "Page") &&
                             pdf_dictionary_get(*child, "Kids") != nullptr);
        if (is_tree_node)
        {
            path.push_back(
                { .number = kid.reference_number, .generation = kid.reference_generation });
            collect_pages(document, *child, inherited, depth + 1, visited, path);
            path.pop_back();
        }
        else
        {
            add_page(document, kid.reference_number, kid.reference_generation, *child, inherited,
                     path);
        }
    }
}

static void add_page(PdfDocument& document, int number, int generation, const PdfObject& node,
                     const PageInheritance& inherited, const std::vector<PdfNode>& path)
{
    PdfPage page;
    page.number = number;
    page.generation = generation;
    page.ancestors = path;
    double user_unit = 0.0;
    if (pdf_get_number(pdf_resolve(document, pdf_dictionary_get(node, "UserUnit")), user_unit) &&
        user_unit > 0.0)
    {
        page.user_unit = user_unit;
    }

    const PdfObject* media_box = pdf_dictionary_get(node, "MediaBox");
    const PdfObject* crop_box = pdf_dictionary_get(node, "CropBox");
    const PdfObject* rotate = pdf_dictionary_get(node, "Rotate");
    const PdfObject* resources = pdf_dictionary_get(node, "Resources");

    if (!read_box(document, media_box != nullptr ? media_box : inherited.media_box,
                  page.media_box))
    {
        page.media_box = DEFAULT_MEDIA_BOX;
    }

    // §14.11.2: the crop box defaults to the media box and is clipped to it.
    if (!read_box(document, crop_box != nullptr ? crop_box : inherited.crop_box, page.crop_box))
    {
        page.crop_box = page.media_box;
    }
    for (int i = 0; i < 2; i++)
    {
        page.crop_box[i] =
            page.crop_box[i] > page.media_box[i] ? page.crop_box[i] : page.media_box[i];
        page.crop_box[i + 2] = page.crop_box[i + 2] < page.media_box[i + 2]
                                   ? page.crop_box[i + 2]
                                   : page.media_box[i + 2];
    }
    if (page.crop_box[0] >= page.crop_box[2] || page.crop_box[1] >= page.crop_box[3])
    {
        page.crop_box = page.media_box;
    }

    int64_t degrees = 0;
    if (pdf_get_int(pdf_resolve(document, rotate != nullptr ? rotate : inherited.rotate), degrees))
    {
        degrees = ((degrees % 360) + 360) % 360;
        if (degrees % 90 != 0)
        {
            log_warning("page object %d: /Rotate %lld isn't a multiple of 90; using 0", number,
                        degrees);
            degrees = 0;
        }
    }
    page.rotate = (int)degrees;

    const PdfObject* resolved_resources =
        pdf_resolve(document, resources != nullptr ? resources : inherited.resources);
    if (resolved_resources->type == PdfType::DICTIONARY)
    {
        page.resources = *resolved_resources;
    }
    else
    {
        page.resources = pdf_make_dictionary();
    }

    document.pages.push_back(page);
}

static bool read_box(PdfDocument& document, const PdfObject* object, std::array<double, 4>& box)
{
    const PdfObject* array = pdf_resolve(document, object);
    if (array->type != PdfType::ARRAY || array->items.size() != 4)
    {
        return false;
    }

    std::array<double, 4> values = {};
    for (size_t i = 0; i < 4; i++)
    {
        if (!pdf_get_number(pdf_resolve(document, &array->items[i]), values[i]))
        {
            return false;
        }
    }

    // §7.9.5: any two diagonally opposite corners; normalise to lower-left, upper-right.
    box[0] = values[0] < values[2] ? values[0] : values[2];
    box[1] = values[1] < values[3] ? values[1] : values[3];
    box[2] = values[0] < values[2] ? values[2] : values[0];
    box[3] = values[1] < values[3] ? values[3] : values[1];
    return box[0] < box[2] && box[1] < box[3];
}

// Position of keyword at or after start, or data.size() if not found.
static size_t find_keyword(const std::vector<uint8_t>& data, size_t start, const char* keyword)
{
    size_t len = strlen(keyword);
    for (size_t position = start; position + len <= data.size(); position++)
    {
        if (memcmp(&data[position], keyword, len) == 0)
        {
            return position;
        }
    }

    return data.size();
}

static bool matches_at(const std::vector<uint8_t>& data, size_t position, const char* keyword)
{
    size_t len = strlen(keyword);
    return position + len <= data.size() && memcmp(&data[position], keyword, len) == 0;
}
