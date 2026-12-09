#include "font/pdf_font.hpp"

#include "file.hpp"
#include "font/font_encoding.hpp"
#include "log.hpp"
#include "pdf/pdf_lexer.hpp"
#include "utf8.hpp"

#include <windows.h>

#include <cstring>
#include <unordered_map>
#include <utility>

constexpr double GLYPH_SPACE_SCALE = 1.0 / 1000.0; // §9.2.4: glyph widths are in 1/1000 em
constexpr int64_t FLAG_SYMBOLIC = 4;               // §9.8.2, Table 123: font descriptor Flags
constexpr int64_t FLAG_ITALIC = 64;
constexpr int64_t FLAG_FORCE_BOLD = 1 << 18;
constexpr int64_t BOLD_WEIGHT = 600;
constexpr size_t MAX_CMAP_TOKENS = 1 << 20; // a ToUnicode CMap bigger than this is cut off
constexpr uint32_t MAX_CMAP_RANGE = 1 << 16;
// Codes are 2 bytes (only Identity CMaps are read), so no CID above this is ever looked up.
constexpr int64_t MAX_CID = 0xFFFF;
constexpr uint32_t SYMBOL_CMAP_BASES[] = { 0x0000, 0xF000, 0xF100, 0xF200 };

// Windows fonts used in place of fonts that aren't embedded, by name prefix.
struct SystemFont
{
    const char* prefix;
    const char* regular;
    const char* bold;
    const char* italic;
    const char* bold_italic;
};

constexpr SystemFont SYSTEM_FONTS[] = {
    { "Helvetica", "arial.ttf", "arialbd.ttf", "ariali.ttf", "arialbi.ttf" },
    { "Arial", "arial.ttf", "arialbd.ttf", "ariali.ttf", "arialbi.ttf" },
    { "Times", "times.ttf", "timesbd.ttf", "timesi.ttf", "timesbi.ttf" },
    { "Courier", "cour.ttf", "courbd.ttf", "couri.ttf", "courbi.ttf" },
    { "Calibri", "calibri.ttf", "calibrib.ttf", "calibrii.ttf", "calibriz.ttf" },
    { "Verdana", "verdana.ttf", "verdanab.ttf", "verdanai.ttf", "verdanaz.ttf" },
    { "Tahoma", "tahoma.ttf", "tahomabd.ttf", "tahoma.ttf", "tahomabd.ttf" },
    { "Georgia", "georgia.ttf", "georgiab.ttf", "georgiai.ttf", "georgiaz.ttf" },
    { "Segoe", "segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf" },
    { "Symbol", "symbol.ttf", "symbol.ttf", "symbol.ttf", "symbol.ttf" },
};
constexpr SystemFont DEFAULT_SYSTEM_FONT = { "", "arial.ttf", "arialbd.ttf", "ariali.ttf",
                                             "arialbi.ttf" };

static void load_simple(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                        PdfFont& font);
static void load_composite(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                           PdfFont& font);
static void load_type3(PdfDocument& document, const PdfObject& dictionary, PdfFont& font);
static bool load_embedded(PdfDocument& document, const PdfObject* descriptor, PdfFont& font);
static bool load_system(const PdfObject* descriptor, const std::string& name, FontFiles& files,
                        PdfFont& font);
static void read_simple_widths(PdfDocument& document, const PdfObject& dictionary,
                               const PdfObject* descriptor, PdfFont& font);
static void read_encoding(PdfDocument& document, const PdfObject& dictionary,
                          std::array<uint32_t, 256>& unicode);
static void map_simple_glyphs(const std::array<uint32_t, 256>& unicode, bool symbolic,
                              bool embedded, PdfFont& font);
static void read_cid_widths(PdfDocument& document, const PdfObject& cid_font, PdfFont& font);
static void read_cid_to_glyph(PdfDocument& document, const PdfObject& cid_font, PdfFont& font);
static std::string strip_subset_prefix(const std::string& name);
static void read_to_unicode(PdfDocument& document, const PdfObject& dictionary,
                            std::unordered_map<uint32_t, uint32_t>& map);
static uint32_t utf16_first(const std::string& bytes);
static uint32_t code_from_bytes(const std::string& bytes);
static int64_t descriptor_flags(PdfDocument& document, const PdfObject* descriptor);

void pdf_font_load(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                   PdfFont& font)
{
    font = PdfFont{};
    const PdfObject* base_font = pdf_dictionary_get_resolved(document, dictionary, "BaseFont");
    font.name = base_font->type == PdfType::NAME ? strip_subset_prefix(base_font->text) : "";

    const PdfObject* subtype = pdf_dictionary_get_resolved(document, dictionary, "Subtype");
    if (pdf_is_name(subtype, "Type0"))
    {
        load_composite(document, dictionary, files, font);
    }
    else if (pdf_is_name(subtype, "Type3"))
    {
        load_type3(document, dictionary, font);
    }
    else
    {
        load_simple(document, dictionary, files, font);
    }
}

bool pdf_font_load_system(const std::string& base_font, FontFiles& files, PdfFont& font)
{
    font = PdfFont{};
    font.name = base_font;
    if (!load_system(nullptr, base_font, files, font))
    {
        return false;
    }

    std::array<uint32_t, 256> unicode = {};
    for (int code = 0; code < 256; code++)
    {
        unicode[(size_t)code] = encoding_win_ansi((uint8_t)code);
    }
    map_simple_glyphs(unicode, false, false, font);
    return true;
}

size_t pdf_font_next_code(const PdfFont& font, const std::string& text, size_t position,
                          uint32_t& code)
{
    if (position >= text.size())
    {
        return 0;
    }

    if (!font.two_byte)
    {
        code = (uint8_t)text[position];
        return 1;
    }

    if (position + 1 >= text.size())
    {
        code = (uint8_t)text[position];
        return 1;
    }
    code = ((uint32_t)(uint8_t)text[position] << 8) | (uint8_t)text[position + 1];
    return 2;
}

double pdf_font_advance(const PdfFont& font, uint32_t code)
{
    if (font.two_byte)
    {
        auto found = font.cid_widths.find(code);
        return found != font.cid_widths.end() ? found->second : font.default_width;
    }

    if (code < 256 && font.has_width[code])
    {
        return font.widths[code];
    }

    // No width in the PDF: take it from the font program itself.
    if (font.usable && code < 256 && font.glyphs[code] != 0)
    {
        return truetype_advance(font.truetype, font.glyphs[code]);
    }
    return font.missing_width;
}

const Path* pdf_font_glyph(PdfFont& font, uint32_t code)
{
    if (!font.usable)
    {
        return nullptr;
    }

    int glyph = 0;
    if (font.two_byte && !font.code_glyphs.empty())
    {
        auto found = font.code_glyphs.find(code);
        glyph = found != font.code_glyphs.end() ? found->second : 0;
    }
    else if (font.two_byte)
    {
        glyph = font.cid_to_glyph.empty()
                    ? (int)code
                    : (code < font.cid_to_glyph.size() ? font.cid_to_glyph[code] : 0);
    }
    else if (code < 256)
    {
        glyph = font.glyphs[code];
    }
    if (glyph <= 0)
    {
        return nullptr;
    }

    auto cached = font.glyph_cache.find(glyph);
    if (cached != font.glyph_cache.end())
    {
        return &cached->second;
    }

    Path path;
    if (!truetype_glyph_path(font.truetype, glyph, path))
    {
        path_clear(path);
    }
    font.glyph_cache[glyph] = path;
    return &font.glyph_cache[glyph];
}

// TrueType, Type1, MMType1 and Type3 fonts: one byte per code (§9.6).
static void load_simple(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                        PdfFont& font)
{
    const PdfObject* descriptor =
        pdf_dictionary_get_resolved(document, dictionary, "FontDescriptor");
    read_simple_widths(document, dictionary, descriptor, font);

    std::array<uint32_t, 256> unicode = {};
    read_encoding(document, dictionary, unicode);

    bool embedded = load_embedded(document, descriptor, font);
    if (!embedded && !load_system(descriptor, font.name, files, font))
    {
        log_warning("font %s: no outlines available; its text won't be drawn", font.name.c_str());
        return;
    }
    if (!embedded)
    {
        // A substitute finds glyphs by Unicode. /ToUnicode (§9.10.3) knows the characters even
        // when the encoding doesn't (a Type 1 font's built-in encoding, symbol fonts).
        std::unordered_map<uint32_t, uint32_t> to_unicode;
        read_to_unicode(document, dictionary, to_unicode);
        for (const std::pair<const uint32_t, uint32_t>& entry : to_unicode)
        {
            if (entry.first < 256 && entry.second != 0)
            {
                unicode[entry.first] = entry.second;
            }
        }
    }

    bool symbolic = (descriptor_flags(document, descriptor) & FLAG_SYMBOLIC) != 0;
    map_simple_glyphs(unicode, symbolic, embedded, font);
}

// Type 3 glyphs are content streams; they aren't drawn yet, but their widths (in /FontMatrix
// units, not 1/1000 em) still move the text position correctly (9.6.5).
static void load_type3(PdfDocument& document, const PdfObject& dictionary, PdfFont& font)
{
    log_warning("font %s: Type 3 fonts aren't drawn yet", font.name.c_str());
    double scale = GLYPH_SPACE_SCALE;
    const PdfObject* matrix = pdf_dictionary_get_resolved(document, dictionary, "FontMatrix");
    if (matrix->type == PdfType::ARRAY && !matrix->items.empty())
    {
        pdf_get_number(pdf_resolve(document, &matrix->items[0]), scale);
    }

    read_simple_widths(document, dictionary, pdf_resolve(document, nullptr), font);
    for (size_t code = 0; code < font.widths.size(); code++)
    {
        font.widths[code] = font.widths[code] / GLYPH_SPACE_SCALE * scale;
    }
}

// Type0 fonts with one descendant CIDFont. Only the Identity CMaps (2-byte codes equal to
// CIDs) are supported, which is what PDF writers use for embedded TrueType.
static void load_composite(PdfDocument& document, const PdfObject& dictionary, FontFiles& files,
                           PdfFont& font)
{
    font.two_byte = true;

    const PdfObject* encoding = pdf_dictionary_get_resolved(document, dictionary, "Encoding");
    if (!pdf_is_name(encoding, "Identity-H") && !pdf_is_name(encoding, "Identity-V"))
    {
        log_warning("font %s: CMap encodings other than Identity aren't supported; treating it "
                    "as Identity",
                    font.name.c_str());
    }

    const PdfObject* descendants =
        pdf_dictionary_get_resolved(document, dictionary, "DescendantFonts");
    if (descendants->type != PdfType::ARRAY || descendants->items.empty())
    {
        log_warning("font %s: no descendant font", font.name.c_str());
        return;
    }
    const PdfObject* cid_font = pdf_resolve(document, &descendants->items[0]);
    if (cid_font->type != PdfType::DICTIONARY)
    {
        return;
    }

    read_cid_widths(document, *cid_font, font);
    const PdfObject* descriptor =
        pdf_dictionary_get_resolved(document, *cid_font, "FontDescriptor");
    if (load_embedded(document, descriptor, font))
    {
        read_cid_to_glyph(document, *cid_font, font);
        return;
    }

    // A substitute font has its own glyph numbering, so CIDs can't be used as glyphs; codes
    // go through /ToUnicode to the substitute's Unicode cmap instead.
    std::unordered_map<uint32_t, uint32_t> to_unicode;
    read_to_unicode(document, dictionary, to_unicode);
    if (to_unicode.empty() || !load_system(descriptor, font.name, files, font))
    {
        font.usable = false;
        log_warning("font %s: composite font without TrueType outlines or a /ToUnicode map; "
                    "its text won't be drawn",
                    font.name.c_str());
        return;
    }
    for (const std::pair<const uint32_t, uint32_t>& entry : to_unicode)
    {
        int glyph = truetype_lookup(font.truetype, font.truetype.cmap_unicode, entry.second);
        if (glyph > 0)
        {
            font.code_glyphs[entry.first] = glyph;
        }
    }
    log_warning("font %s: composite font without TrueType outlines; drawn with a substitute",
                font.name.c_str());
}

// FontFile2 is an embedded TrueType program (§9.9).
static bool load_embedded(PdfDocument& document, const PdfObject* descriptor, PdfFont& font)
{
    if (descriptor->type != PdfType::DICTIONARY)
    {
        return false;
    }

    const PdfObject* file = pdf_dictionary_get_resolved(document, *descriptor, "FontFile2");
    if (file->type != PdfType::STREAM)
    {
        if (pdf_dictionary_get(*descriptor, "FontFile") != nullptr ||
            pdf_dictionary_get(*descriptor, "FontFile3") != nullptr)
        {
            log_warning("font %s: Type 1 / CFF font programs aren't supported yet; using a "
                        "substitute",
                        font.name.c_str());
        }
        return false;
    }

    std::vector<uint8_t> data;
    if (!pdf_document_decode_stream(document, *file, data) || !truetype_load(data, font.truetype))
    {
        log_warning("font %s: can't read the embedded TrueType font", font.name.c_str());
        return false;
    }

    font.usable = true;
    return true;
}

static bool load_system(const PdfObject* descriptor, const std::string& name, FontFiles& files,
                        PdfFont& font)
{
    const SystemFont* match = &DEFAULT_SYSTEM_FONT;
    for (const SystemFont& candidate : SYSTEM_FONTS)
    {
        if (name.compare(0, strlen(candidate.prefix), candidate.prefix) == 0)
        {
            match = &candidate;
            break;
        }
    }

    bool bold = name.find("Bold") != std::string::npos || name.find("Black") != std::string::npos;
    bool italic =
        name.find("Italic") != std::string::npos || name.find("Oblique") != std::string::npos;
    if (descriptor != nullptr && descriptor->type == PdfType::DICTIONARY)
    {
        int64_t weight = 0;
        int64_t flags = 0;
        pdf_get_int(pdf_dictionary_get(*descriptor, "FontWeight"), weight);
        pdf_get_int(pdf_dictionary_get(*descriptor, "Flags"), flags);
        bold = bold || weight >= BOLD_WEIGHT || (flags & FLAG_FORCE_BOLD) != 0;
        italic = italic || (flags & FLAG_ITALIC) != 0;
    }

    const char* file_name = match->regular;
    if (bold && italic)
    {
        file_name = match->bold_italic;
    }
    else if (bold)
    {
        file_name = match->bold;
    }
    else if (italic)
    {
        file_name = match->italic;
    }

    auto cached = files.files.find(file_name);
    if (cached == files.files.end())
    {
        std::string folder = file_windows_folder();
        if (folder.empty())
        {
            return false;
        }

        std::vector<uint8_t> data;
        if (!file_read_all(folder + "Fonts\\" + file_name, data))
        {
            return false;
        }
        files.files[file_name] = data;
        cached = files.files.find(file_name);
    }

    if (!truetype_load(cached->second, font.truetype))
    {
        log_warning("can't read the Windows font %s", file_name);
        return false;
    }

    font.usable = true;
    return true;
}

// §9.6.2.1: /FirstChar and /Widths, in glyph space (1/1000 em). /MissingWidth for the rest.
static void read_simple_widths(PdfDocument& document, const PdfObject& dictionary,
                               const PdfObject* descriptor, PdfFont& font)
{
    if (descriptor->type == PdfType::DICTIONARY)
    {
        double missing = 0.0;
        if (pdf_get_number(pdf_dictionary_get_resolved(document, *descriptor, "MissingWidth"),
                           missing))
        {
            font.missing_width = missing * GLYPH_SPACE_SCALE;
        }
    }

    int64_t first_char = 0;
    pdf_get_int(pdf_dictionary_get_resolved(document, dictionary, "FirstChar"), first_char);
    const PdfObject* widths = pdf_dictionary_get_resolved(document, dictionary, "Widths");
    if (widths->type != PdfType::ARRAY)
    {
        return;
    }

    for (size_t i = 0; i < widths->items.size(); i++)
    {
        int64_t code = first_char + (int64_t)i;
        double width = 0.0;
        if (code < 0 || code > 255 ||
            !pdf_get_number(pdf_resolve(document, &widths->items[i]), width))
        {
            continue;
        }
        font.widths[(size_t)code] = width * GLYPH_SPACE_SCALE;
        font.has_width[(size_t)code] = true;
    }
}

// §9.6.6.1: a base encoding (WinAnsi used for all of them here) changed by /Differences, a list
// of codes followed by the glyph names from that code on.
static void read_encoding(PdfDocument& document, const PdfObject& dictionary,
                          std::array<uint32_t, 256>& unicode)
{
    for (int code = 0; code < 256; code++)
    {
        unicode[(size_t)code] = encoding_win_ansi((uint8_t)code);
    }

    const PdfObject* encoding = pdf_dictionary_get_resolved(document, dictionary, "Encoding");
    if (encoding->type != PdfType::DICTIONARY)
    {
        return;
    }

    const PdfObject* differences = pdf_dictionary_get_resolved(document, *encoding, "Differences");
    if (differences->type != PdfType::ARRAY)
    {
        return;
    }

    int64_t code = 0;
    for (const PdfObject& item : differences->items)
    {
        if (item.type == PdfType::INT)
        {
            code = item.integer;
            continue;
        }
        if (item.type == PdfType::NAME && code >= 0 && code < 256)
        {
            unicode[(size_t)code] = encoding_glyph_name_to_unicode(item.text);
            code++;
        }
    }
}

// §9.6.6.4: how codes of a simple TrueType font find their glyphs. A non-symbolic font goes
// through Unicode and the (3,1) cmap; a symbolic one uses its (3,0) or (1,0) cmap with the code
// itself. When one way finds nothing, the others are tried.
static void map_simple_glyphs(const std::array<uint32_t, 256>& unicode, bool symbolic,
                              bool embedded, PdfFont& font)
{
    const TrueTypeFont& truetype = font.truetype;
    bool has_cmap =
        truetype.cmap_unicode != 0 || truetype.cmap_symbol != 0 || truetype.cmap_mac_roman != 0;

    for (uint32_t code = 0; code < 256; code++)
    {
        int glyph = 0;
        bool try_unicode_first = !symbolic || !embedded;
        if (try_unicode_first && unicode[code] != 0)
        {
            glyph = truetype_lookup(truetype, truetype.cmap_unicode, unicode[code]);
        }
        for (uint32_t base : SYMBOL_CMAP_BASES)
        {
            if (glyph == 0)
            {
                glyph = truetype_lookup(truetype, truetype.cmap_symbol, base + code);
            }
        }
        if (glyph == 0 && embedded)
        {
            // Codes index a substitute font's Mac table meaninglessly; only embedded fonts.
            glyph = truetype_lookup(truetype, truetype.cmap_mac_roman, code);
        }
        if (glyph == 0 && unicode[code] != 0)
        {
            glyph = truetype_lookup(truetype, truetype.cmap_unicode, unicode[code]);
        }
        if (glyph == 0 && !has_cmap && embedded)
        {
            glyph = (int)code; // no cmap at all: codes are glyph numbers
        }
        font.glyphs[code] = glyph;
    }
}

// §9.7.4.3: /W lists "c [w1 w2 ...]" (widths from CID c on) or "c_first c_last w".
static void read_cid_widths(PdfDocument& document, const PdfObject& cid_font, PdfFont& font)
{
    double default_width = 1000.0;
    if (pdf_get_number(pdf_dictionary_get_resolved(document, cid_font, "DW"), default_width))
    {
        font.default_width = default_width * GLYPH_SPACE_SCALE;
    }

    const PdfObject* widths = pdf_dictionary_get_resolved(document, cid_font, "W");
    if (widths->type != PdfType::ARRAY)
    {
        return;
    }

    size_t i = 0;
    while (i < widths->items.size())
    {
        int64_t first = 0;
        if (!pdf_get_int(pdf_resolve(document, &widths->items[i]), first) ||
            i + 1 >= widths->items.size())
        {
            return;
        }
        const PdfObject* next = pdf_resolve(document, &widths->items[i + 1]);
        if (next->type == PdfType::ARRAY)
        {
            size_t count = first < 0 || first > MAX_CID ? 0 : (size_t)(MAX_CID - first + 1);
            for (size_t j = 0; j < next->items.size() && j < count; j++)
            {
                double width = 0.0;
                if (pdf_get_number(pdf_resolve(document, &next->items[j]), width))
                {
                    font.cid_widths[(uint32_t)(first + (int64_t)j)] = width * GLYPH_SPACE_SCALE;
                }
            }
            i += 2;
            continue;
        }

        int64_t last = 0;
        double width = 0.0;
        if (i + 2 >= widths->items.size() || !pdf_get_int(next, last) ||
            !pdf_get_number(pdf_resolve(document, &widths->items[i + 2]), width) || last < first ||
            first < 0 || first > MAX_CID)
        {
            return;
        }
        last = last < MAX_CID ? last : MAX_CID;
        for (int64_t cid = first; cid <= last; cid++)
        {
            font.cid_widths[(uint32_t)cid] = width * GLYPH_SPACE_SCALE;
        }
        i += 3;
    }
}

// §9.7.4.2: /CIDToGIDMap is /Identity or a stream of 2-byte glyph numbers indexed by CID.
static void read_cid_to_glyph(PdfDocument& document, const PdfObject& cid_font, PdfFont& font)
{
    const PdfObject* map = pdf_dictionary_get_resolved(document, cid_font, "CIDToGIDMap");
    if (map->type != PdfType::STREAM)
    {
        return;
    }

    std::vector<uint8_t> data;
    if (!pdf_document_decode_stream(document, *map, data))
    {
        return;
    }
    for (size_t i = 0; i + 1 < data.size(); i += 2)
    {
        font.cid_to_glyph.push_back((uint16_t)((data[i] << 8) | data[i + 1]));
    }
}

// §9.6.4: embedded subsets are named "ABCDEF+RealName".
// §9.10.3: a /ToUnicode CMap. Its bfchar entries map one code to a string, its bfrange
// entries a range of codes to consecutive strings (or to an array of strings). Only the first
// character of each string is kept: a glyph is looked up by one character.
static void read_to_unicode(PdfDocument& document, const PdfObject& dictionary,
                            std::unordered_map<uint32_t, uint32_t>& map)
{
    map.clear();
    const PdfObject* stream = pdf_dictionary_get_resolved(document, dictionary, "ToUnicode");
    std::vector<uint8_t> data;
    if (stream->type != PdfType::STREAM || !pdf_document_decode_stream(document, *stream, data))
    {
        return;
    }

    PdfLexer lexer;
    pdf_lexer_init(lexer, data.data(), data.size(), 0);
    std::vector<PdfToken> tokens;
    PdfToken token;
    while (pdf_lexer_next(lexer, token) && tokens.size() < MAX_CMAP_TOKENS)
    {
        tokens.push_back(token);
    }

    for (size_t i = 0; i < tokens.size(); i++)
    {
        if (pdf_token_is_keyword(tokens[i], "beginbfchar"))
        {
            for (i++; i + 1 < tokens.size() && !pdf_token_is_keyword(tokens[i], "endbfchar");
                 i += 2)
            {
                if (tokens[i].type == PdfTokenType::STRING &&
                    tokens[i + 1].type == PdfTokenType::STRING)
                {
                    map[code_from_bytes(tokens[i].text)] = utf16_first(tokens[i + 1].text);
                }
            }
        }
        else if (pdf_token_is_keyword(tokens[i], "beginbfrange"))
        {
            for (i++; i + 2 < tokens.size() && !pdf_token_is_keyword(tokens[i], "endbfrange");)
            {
                if (tokens[i].type != PdfTokenType::STRING ||
                    tokens[i + 1].type != PdfTokenType::STRING)
                {
                    i++;
                    continue;
                }
                uint32_t low = code_from_bytes(tokens[i].text);
                uint32_t high = code_from_bytes(tokens[i + 1].text);
                if (high < low || high - low > MAX_CMAP_RANGE)
                {
                    i += 3;
                    continue;
                }
                if (tokens[i + 2].type == PdfTokenType::STRING)
                {
                    uint32_t first = utf16_first(tokens[i + 2].text);
                    for (uint32_t code = low; code <= high; code++)
                    {
                        map[code] = first + (code - low);
                    }
                    i += 3;
                    continue;
                }
                // [ <dst> <dst> ... ]: one string per code.
                size_t j = i + 2;
                if (tokens[j].type == PdfTokenType::ARRAY_BEGIN)
                {
                    j++;
                    for (uint32_t code = low;
                         j < tokens.size() && tokens[j].type == PdfTokenType::STRING &&
                         code <= high;
                         code++, j++)
                    {
                        map[code] = utf16_first(tokens[j].text);
                    }
                    while (j < tokens.size() && tokens[j].type != PdfTokenType::ARRAY_END)
                    {
                        j++;
                    }
                }
                i = j + 1;
            }
        }
    }
}

// The first character of a UTF-16BE string (a surrogate pair is one character).
static uint32_t utf16_first(const std::string& bytes)
{
    if (bytes.size() < 2)
    {
        return bytes.empty() ? 0 : (uint8_t)bytes[0];
    }
    uint32_t first = ((uint32_t)(uint8_t)bytes[0] << 8) | (uint8_t)bytes[1];
    if (first >= 0xD800 && first < 0xDC00 && bytes.size() >= 4)
    {
        uint32_t second = ((uint32_t)(uint8_t)bytes[2] << 8) | (uint8_t)bytes[3];
        return 0x10000 + ((first - 0xD800) << 10) + (second - 0xDC00);
    }
    return first;
}

// A code from a CMap string: its bytes, big-endian.
static uint32_t code_from_bytes(const std::string& bytes)
{
    uint32_t code = 0;
    for (size_t i = 0; i < bytes.size() && i < 4; i++)
    {
        code = (code << 8) | (uint8_t)bytes[i];
    }
    return code;
}

static std::string strip_subset_prefix(const std::string& name)
{
    if (name.size() > 7 && name[6] == '+')
    {
        for (int i = 0; i < 6; i++)
        {
            if (name[(size_t)i] < 'A' || name[(size_t)i] > 'Z')
            {
                return name;
            }
        }
        return name.substr(7);
    }
    return name;
}

static int64_t descriptor_flags(PdfDocument& document, const PdfObject* descriptor)
{
    int64_t flags = 0;
    if (descriptor->type == PdfType::DICTIONARY)
    {
        pdf_get_int(pdf_dictionary_get_resolved(document, *descriptor, "Flags"), flags);
    }
    return flags;
}
