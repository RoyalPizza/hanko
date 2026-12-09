#include "pdf/pdf_writer.hpp"

#include "log.hpp"
#include "pdf/pdf_serialize.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

constexpr uint64_t FOUR_BYTE_LIMIT = 0xFFFFFFFFull;

struct WrittenObject
{
    int number = 0;
    int generation = 0;
    size_t offset = 0;
};

static void append_text(std::vector<uint8_t>& out, const std::string& text);
static void write_object(const PdfUpdateObject& item, std::vector<uint8_t>& out);
static PdfObject make_trailer(const PdfDocument& document, int size);
static void write_xref_table(const std::vector<WrittenObject>& written, const PdfObject& trailer,
                             std::vector<uint8_t>& out);
static void write_xref_stream(std::vector<WrittenObject>& written, PdfObject trailer,
                              int stream_number, std::vector<uint8_t>& out);
static bool by_number(const WrittenObject& a, const WrittenObject& b);

void pdf_update_init(const PdfDocument& document, PdfUpdate& update)
{
    update.objects.clear();

    // Not the trailer's /Size itself: pdf_xref_load already grew the xref to it when it is
    // believable, and a crafted one (2^31, 2^40) would make numbers that overflow an int or
    // that no reader, this one included, accepts.
    size_t size = document.xref.size();
    update.next_number = size > 0 ? (int)size : 1;
}

int pdf_update_add(PdfUpdate& update, const PdfObject& object)
{
    PdfUpdateObject item;
    item.number = update.next_number++;
    item.generation = 0;
    item.object = object;
    update.objects.push_back(item);
    return item.number;
}

void pdf_update_replace(PdfUpdate& update, int number, int generation, const PdfObject& object)
{
    for (PdfUpdateObject& item : update.objects)
    {
        if (item.number == number)
        {
            item.generation = generation;
            item.object = object;
            return;
        }
    }

    PdfUpdateObject item;
    item.number = number;
    item.generation = generation;
    item.object = object;
    update.objects.push_back(item);
}

const PdfObject* pdf_update_find(const PdfUpdate& update, int number)
{
    for (const PdfUpdateObject& entry : update.objects)
    {
        if (entry.number == number)
        {
            return &entry.object;
        }
    }
    return nullptr;
}

void pdf_update_init_new(PdfUpdate& update)
{
    update.objects.clear();
    update.next_number = 1;
}

bool pdf_write_new(const PdfUpdate& update, int root_number, std::vector<uint8_t>& out)
{
    int count = (int)update.objects.size();
    std::vector<bool> seen((size_t)count + 1, false);
    for (const PdfUpdateObject& item : update.objects)
    {
        if (item.number < 1 || item.number > count || seen[(size_t)item.number])
        {
            log_error("new PDF: objects must be numbered 1 to %d once each", count);
            return false;
        }
        seen[(size_t)item.number] = true;
    }

    // §7.5.2: a comment line of bytes over 127 right after the header marks the file binary.
    out.clear();
    append_text(out, "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n");

    std::vector<size_t> offsets((size_t)count + 1, 0);
    for (const PdfUpdateObject& item : update.objects)
    {
        offsets[(size_t)item.number] = out.size();
        write_object(item, out);
    }

    // §7.5.4: object 0 is the head of the free list; every entry is exactly 20 bytes.
    size_t xref_offset = out.size();
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "xref\n0 %d\n0000000000 65535 f\r\n", count + 1);
    append_text(out, buffer);
    for (int number = 1; number <= count; number++)
    {
        snprintf(buffer, sizeof(buffer), "%010zu 00000 n\r\n", offsets[(size_t)number]);
        append_text(out, buffer);
    }

    PdfObject trailer = pdf_make_dictionary();
    pdf_dictionary_set(trailer, "Size", pdf_make_int(count + 1));
    pdf_dictionary_set(trailer, "Root", pdf_make_reference(root_number, 0));
    std::string text = "trailer\n";
    pdf_serialize(trailer, text);
    append_text(out, text);
    snprintf(buffer, sizeof(buffer), "\nstartxref\n%zu\n%%%%EOF\n", xref_offset);
    append_text(out, buffer);
    return true;
}

bool pdf_update_write(const PdfDocument& document, const PdfUpdate& update,
                      std::vector<uint8_t>& out)
{
    if (document.encrypted)
    {
        log_error("can't write to an encrypted PDF");
        return false;
    }

    if (document.repaired)
    {
        // Its old xref is wrong, so a /Prev chain to it would carry the damage forward.
        log_error("this file's xref is damaged; appending to it isn't supported yet");
        return false;
    }

    out = document.data;
    if (out.empty() || (out.back() != '\n' && out.back() != '\r'))
    {
        out.push_back('\n');
    }

    std::vector<WrittenObject> written;
    for (const PdfUpdateObject& item : update.objects)
    {
        WrittenObject entry;
        entry.number = item.number;
        entry.generation = item.generation;
        entry.offset = out.size();
        written.push_back(entry);
        write_object(item, out);
    }

    int size = update.next_number;
    for (const PdfUpdateObject& item : update.objects)
    {
        if (item.number >= size)
        {
            size = item.number + 1;
        }
    }

    size_t xref_offset = out.size();
    if (document.last_xref_is_stream)
    {
        // §7.5.8.4: updates to a file with xref streams use an xref stream too. It takes the
        // next object number for itself.
        int stream_number = size;
        PdfObject trailer = make_trailer(document, size + 1);
        write_xref_stream(written, trailer, stream_number, out);
    }
    else
    {
        PdfObject trailer = make_trailer(document, size);
        write_xref_table(written, trailer, out);
    }

    char buffer[64];
    snprintf(buffer, sizeof(buffer), "startxref\n%zu\n%%%%EOF\n", xref_offset);
    append_text(out, buffer);
    return true;
}

static void append_text(std::vector<uint8_t>& out, const std::string& text)
{
    out.insert(out.end(), text.begin(), text.end());
}

static void write_object(const PdfUpdateObject& item, std::vector<uint8_t>& out)
{
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "%d %d obj\n", item.number, item.generation);
    append_text(out, buffer);

    std::string text;
    if (item.object.type == PdfType::STREAM)
    {
        PdfObject dictionary = item.object;
        pdf_dictionary_set(dictionary, "Length", pdf_make_int((int64_t)item.object.stream.size()));
        pdf_serialize(dictionary, text);
        text += "\nstream\n";
        append_text(out, text);
        out.insert(out.end(), item.object.stream.begin(), item.object.stream.end());
        append_text(out, "\nendstream\nendobj\n");
        return;
    }

    pdf_serialize(item.object, text);
    text += "\nendobj\n";
    append_text(out, text);
}

// The new trailer keeps the document's identity and links to the previous xref section.
static PdfObject make_trailer(const PdfDocument& document, int size)
{
    PdfObject trailer = pdf_make_dictionary();
    pdf_dictionary_set(trailer, "Size", pdf_make_int(size));

    const char* kept_keys[] = { "Root", "Info", "ID" };
    for (const char* key : kept_keys)
    {
        const PdfObject* value = pdf_dictionary_get(document.trailer, key);
        if (value != nullptr)
        {
            pdf_dictionary_set(trailer, key, *value);
        }
    }

    pdf_dictionary_set(trailer, "Prev", pdf_make_int((int64_t)document.last_xref_offset));
    return trailer;
}

// §7.5.4: one subsection per run of consecutive object numbers; each entry is exactly 20
// bytes.
static void write_xref_table(const std::vector<WrittenObject>& written, const PdfObject& trailer,
                             std::vector<uint8_t>& out)
{
    std::vector<WrittenObject> sorted = written;
    std::sort(sorted.begin(), sorted.end(), by_number);

    append_text(out, "xref\n");
    char buffer[64];
    size_t i = 0;
    while (i < sorted.size())
    {
        size_t run_end = i + 1;
        while (run_end < sorted.size() && sorted[run_end].number == sorted[run_end - 1].number + 1)
        {
            run_end++;
        }

        snprintf(buffer, sizeof(buffer), "%d %zu\n", sorted[i].number, run_end - i);
        append_text(out, buffer);
        for (size_t j = i; j < run_end; j++)
        {
            snprintf(buffer, sizeof(buffer), "%010zu %05d n\r\n", sorted[j].offset,
                     sorted[j].generation);
            append_text(out, buffer);
        }
        i = run_end;
    }

    std::string text = "trailer\n";
    pdf_serialize(trailer, text);
    text += "\n";
    append_text(out, text);
}

// §7.5.8: the same entries as binary rows (type 1, offset, generation), uncompressed.
static void write_xref_stream(std::vector<WrittenObject>& written, PdfObject trailer,
                              int stream_number, std::vector<uint8_t>& out)
{
    WrittenObject self;
    self.number = stream_number;
    self.generation = 0;
    self.offset = out.size();
    written.push_back(self);

    std::vector<WrittenObject> sorted = written;
    std::sort(sorted.begin(), sorted.end(), by_number);

    int offset_width = 4;
    for (const WrittenObject& entry : sorted)
    {
        if ((uint64_t)entry.offset > FOUR_BYTE_LIMIT)
        {
            offset_width = 8;
        }
    }

    PdfObject index = pdf_make_array();
    std::vector<uint8_t> rows;
    size_t i = 0;
    while (i < sorted.size())
    {
        size_t run_end = i + 1;
        while (run_end < sorted.size() && sorted[run_end].number == sorted[run_end - 1].number + 1)
        {
            run_end++;
        }
        index.items.push_back(pdf_make_int(sorted[i].number));
        index.items.push_back(pdf_make_int((int64_t)(run_end - i)));

        for (size_t j = i; j < run_end; j++)
        {
            rows.push_back(1);
            for (int b = offset_width - 1; b >= 0; b--)
            {
                rows.push_back((uint8_t)((uint64_t)sorted[j].offset >> (8 * b)));
            }
            rows.push_back((uint8_t)(sorted[j].generation >> 8));
            rows.push_back((uint8_t)sorted[j].generation);
        }
        i = run_end;
    }

    PdfObject widths = pdf_make_array();
    widths.items.push_back(pdf_make_int(1));
    widths.items.push_back(pdf_make_int(offset_width));
    widths.items.push_back(pdf_make_int(2));

    trailer.type = PdfType::STREAM;
    pdf_dictionary_set(trailer, "Type", pdf_make_name("XRef"));
    pdf_dictionary_set(trailer, "W", widths);
    pdf_dictionary_set(trailer, "Index", index);
    trailer.stream = rows;

    PdfUpdateObject item;
    item.number = stream_number;
    item.generation = 0;
    item.object = trailer;
    write_object(item, out);
}

static bool by_number(const WrittenObject& a, const WrittenObject& b)
{
    return a.number < b.number;
}
