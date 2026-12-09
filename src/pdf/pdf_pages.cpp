#include "pdf/pdf_pages.hpp"

#include "log.hpp"

#include <array>
#include <cstdint>
#include <vector>

constexpr int MAX_TREE_DEPTH = 64; // nodes above a page; deeper trees are damaged or crafted

// One inserted page to put in its parent's /Kids, after the page object anchor.
struct KidInsert
{
    int parent_number = 0;
    int parent_generation = 0;
    int anchor = 0;
    int number = 0;
};

static PdfObject page_dictionary(const PdfPage& page);
static PdfObject box_array(const std::array<double, 4>& box);
static const PdfObject* newest_object(PdfDocument& document, const PdfUpdate& update, int number);
static bool add_to_parent(PdfDocument& document, PdfUpdate& update,
                          const std::vector<KidInsert>& inserts, size_t first);
static bool raise_counts(PdfDocument& document, PdfUpdate& update, int number, int generation,
                         PdfObject node, int64_t added);

int pdf_pages_insert_blank(PdfDocument& document, size_t after)
{
    if (after >= document.pages.size())
    {
        return -1;
    }

    const PdfPage& anchor = document.pages[after];
    PdfPage page;
    page.media_box = anchor.media_box;
    page.crop_box = anchor.crop_box;
    page.rotate = anchor.rotate;
    page.resources = pdf_make_dictionary();
    page.parent_number = anchor.parent_number;
    page.parent_generation = anchor.parent_generation;
    page.inserted = true;
    document.pages.insert(document.pages.begin() + (ptrdiff_t)after + 1, page);
    return (int)after + 1;
}

bool pdf_pages_any_inserted(const PdfDocument& document)
{
    for (const PdfPage& page : document.pages)
    {
        if (page.inserted)
        {
            return true;
        }
    }
    return false;
}

bool pdf_pages_write(PdfDocument& document, PdfUpdate& update)
{
    // Each inserted page goes after the nearest page before it that is in the file.
    std::vector<KidInsert> inserts;
    int anchor = 0;
    for (PdfPage& page : document.pages)
    {
        if (!page.inserted)
        {
            anchor = page.number;
            continue;
        }
        if (anchor <= 0 || page.parent_number <= 0)
        {
            log_error("can't add a page here: the page tree's root isn't an object");
            return false;
        }
        page.number = pdf_update_add(update, pdf_make_null()); // its number, filled in below
        page.generation = 0;
        pdf_update_replace(update, page.number, 0, page_dictionary(page));
        inserts.push_back({ .parent_number = page.parent_number,
                            .parent_generation = page.parent_generation,
                            .anchor = anchor,
                            .number = page.number });
    }

    // Each parent once, with all its new kids.
    for (size_t i = 0; i < inserts.size(); i++)
    {
        bool done = false;
        for (size_t j = 0; j < i; j++)
        {
            done = done || inserts[j].parent_number == inserts[i].parent_number;
        }
        if (!done && !add_to_parent(document, update, inserts, i))
        {
            return false;
        }
    }
    return true;
}

// A blank page: no contents, no resources of its own, its size and rotation set on it so
// nothing is inherited differently from its neighbour (§7.7.3.3, Table 30).
static PdfObject page_dictionary(const PdfPage& page)
{
    PdfObject dictionary = pdf_make_dictionary();
    pdf_dictionary_set(dictionary, "Type", pdf_make_name("Page"));
    pdf_dictionary_set(dictionary, "Parent",
                       pdf_make_reference(page.parent_number, page.parent_generation));
    pdf_dictionary_set(dictionary, "MediaBox", box_array(page.media_box));
    if (page.crop_box != page.media_box)
    {
        pdf_dictionary_set(dictionary, "CropBox", box_array(page.crop_box));
    }
    pdf_dictionary_set(dictionary, "Rotate", pdf_make_int(page.rotate));
    pdf_dictionary_set(dictionary, "Resources", pdf_make_dictionary());
    return dictionary;
}

static PdfObject box_array(const std::array<double, 4>& box)
{
    PdfObject array = pdf_make_array();
    for (double value : box)
    {
        array.items.push_back(pdf_make_real(value));
    }
    return array;
}

// The object as this update leaves it: its new version if the update has one.
static const PdfObject* newest_object(PdfDocument& document, const PdfUpdate& update, int number)
{
    const PdfObject* changed = pdf_update_find(update, number);
    return changed != nullptr ? changed : pdf_document_get(document, number);
}

// The parent of inserts[first] gets a new version: its /Kids with each new page right after
// its anchor, and /Count raised, on it and every node above it. An indirect /Kids array is
// copied inline rather than changed.
static bool add_to_parent(PdfDocument& document, PdfUpdate& update,
                          const std::vector<KidInsert>& inserts, size_t first)
{
    int parent = inserts[first].parent_number;
    const PdfObject* node = newest_object(document, update, parent);
    const PdfObject* kids = node->type == PdfType::DICTIONARY
                                ? pdf_resolve(document, pdf_dictionary_get(*node, "Kids"))
                                : nullptr;
    if (kids == nullptr || kids->type != PdfType::ARRAY)
    {
        log_error("page tree node %d has no /Kids array; can't add a page to it", parent);
        return false;
    }

    PdfObject new_kids = pdf_make_array();
    int64_t added = 0;
    for (const PdfObject& kid : kids->items)
    {
        new_kids.items.push_back(kid);
        if (kid.type != PdfType::REFERENCE)
        {
            continue;
        }
        for (const KidInsert& insert : inserts)
        {
            if (insert.parent_number == parent && insert.anchor == kid.reference_number)
            {
                new_kids.items.push_back(pdf_make_reference(insert.number, 0));
                added++;
            }
        }
    }
    int64_t expected = 0;
    for (const KidInsert& insert : inserts)
    {
        expected += insert.parent_number == parent ? 1 : 0;
    }
    if (added != expected)
    {
        log_error("a page isn't in its parent's /Kids (node %d); can't add a page after it",
                  parent);
        return false;
    }

    PdfObject updated = *node;
    pdf_dictionary_set(updated, "Kids", new_kids);
    return raise_counts(document, update, parent, inserts[first].parent_generation, updated,
                        added);
}

// The node (object number) gets /Count raised by added and goes into the update; then the same
// for each node above it, through /Parent, up to the root.
static bool raise_counts(PdfDocument& document, PdfUpdate& update, int number, int generation,
                         PdfObject node, int64_t added)
{
    for (int depth = 0; depth < MAX_TREE_DEPTH; depth++)
    {
        int64_t count = 0;
        pdf_get_int(pdf_resolve(document, pdf_dictionary_get(node, "Count")), count);
        pdf_dictionary_set(node, "Count", pdf_make_int(count + added));
        const PdfObject* parent = pdf_dictionary_get(node, "Parent");
        bool has_parent = parent != nullptr && parent->type == PdfType::REFERENCE;
        int parent_number = has_parent ? parent->reference_number : 0;
        int parent_generation = has_parent ? parent->reference_generation : 0;
        pdf_update_replace(update, number, generation, node);
        if (parent_number <= 0)
        {
            return true; // the root
        }

        const PdfObject* above = newest_object(document, update, parent_number);
        if (above->type != PdfType::DICTIONARY)
        {
            log_warning("page tree node %d has a broken /Parent; counts above it unchanged",
                        number);
            return true;
        }
        node = *above;
        number = parent_number;
        generation = parent_generation;
    }
    log_error("page tree is deeper than %d; can't add a page", MAX_TREE_DEPTH);
    return false;
}
