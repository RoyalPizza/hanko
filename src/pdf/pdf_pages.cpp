#include "pdf/pdf_pages.hpp"

#include "log.hpp"

#include <array>
#include <cstdint>
#include <vector>

// One inserted page to put in its parent's /Kids, after the page object anchor.
struct KidInsert
{
    PdfNode parent;
    int anchor = 0;
    int number = 0;
};

static PdfObject page_dictionary(const PdfPage& page);
static PdfObject box_array(const std::array<double, 4>& box);
static const PdfObject* newest_object(PdfDocument& document, const PdfUpdate& update, int number);
static bool add_to_parent(PdfDocument& document, PdfUpdate& update,
                          const std::vector<KidInsert>& inserts, size_t first);
static bool set_counts(PdfDocument& document, PdfUpdate& update);
static bool has_ancestor(const PdfPage& page, int number);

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
    page.user_unit = anchor.user_unit;
    page.resources = pdf_make_dictionary();
    page.ancestors = anchor.ancestors;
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
    if (!pdf_pages_any_inserted(document))
    {
        return true;
    }
    if (document.page_tree_partial)
    {
        log_error("can't add pages to this file: part of its page tree couldn't be read");
        return false;
    }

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
        if (anchor <= 0 || page.ancestors.empty())
        {
            log_error("can't add a page here: the page tree's root isn't an object");
            return false;
        }
        page.number = pdf_update_add(update, pdf_make_null()); // its number, filled in below
        page.generation = 0;
        pdf_update_replace(update, page.number, 0, page_dictionary(page));
        inserts.push_back(
            { .parent = page.ancestors.back(), .anchor = anchor, .number = page.number });
    }

    // Each parent once, with all its new kids; then the counts along the way to the root.
    for (size_t i = 0; i < inserts.size(); i++)
    {
        bool done = false;
        for (size_t j = 0; j < i; j++)
        {
            done = done || inserts[j].parent.number == inserts[i].parent.number;
        }
        if (!done && !add_to_parent(document, update, inserts, i))
        {
            return false;
        }
    }
    return set_counts(document, update);
}

// A blank page: no contents, no resources of its own, its size, rotation and unit set on it
// so nothing is inherited differently from its neighbour (§7.7.3.3, Table 30).
static PdfObject page_dictionary(const PdfPage& page)
{
    const PdfNode& parent = page.ancestors.back();
    PdfObject dictionary = pdf_make_dictionary();
    pdf_dictionary_set(dictionary, "Type", pdf_make_name("Page"));
    pdf_dictionary_set(dictionary, "Parent", pdf_make_reference(parent.number, parent.generation));
    pdf_dictionary_set(dictionary, "MediaBox", box_array(page.media_box));
    if (page.crop_box != page.media_box)
    {
        pdf_dictionary_set(dictionary, "CropBox", box_array(page.crop_box));
    }
    pdf_dictionary_set(dictionary, "Rotate", pdf_make_int(page.rotate));
    if (page.user_unit != 1.0)
    {
        pdf_dictionary_set(dictionary, "UserUnit", pdf_make_real(page.user_unit));
    }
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

// The parent of inserts[first] gets a new version with each new page in its /Kids right after
// its anchor. An indirect /Kids array is copied inline rather than changed.
static bool add_to_parent(PdfDocument& document, PdfUpdate& update,
                          const std::vector<KidInsert>& inserts, size_t first)
{
    const PdfNode& parent = inserts[first].parent;
    const PdfObject* node = newest_object(document, update, parent.number);
    const PdfObject* kids = node->type == PdfType::DICTIONARY
                                ? pdf_resolve(document, pdf_dictionary_get(*node, "Kids"))
                                : nullptr;
    if (kids == nullptr || kids->type != PdfType::ARRAY)
    {
        log_error("page tree node %d has no /Kids array; can't add a page to it", parent.number);
        return false;
    }

    PdfObject new_kids = pdf_make_array();
    int added = 0;
    for (const PdfObject& kid : kids->items)
    {
        new_kids.items.push_back(kid);
        if (kid.type != PdfType::REFERENCE)
        {
            continue;
        }
        for (const KidInsert& insert : inserts)
        {
            if (insert.parent.number == parent.number && insert.anchor == kid.reference_number)
            {
                new_kids.items.push_back(pdf_make_reference(insert.number, 0));
                added++;
            }
        }
    }
    int expected = 0;
    for (const KidInsert& insert : inserts)
    {
        expected += insert.parent.number == parent.number ? 1 : 0;
    }
    if (added != expected)
    {
        log_error("a page isn't in its parent's /Kids (node %d); can't add a page after it",
                  parent.number);
        return false;
    }

    PdfObject updated = *node;
    pdf_dictionary_set(updated, "Kids", new_kids);
    pdf_update_replace(update, parent.number, parent.generation, updated);
    return true;
}

// Every node above an inserted page gets /Count set to the pages now under it, counted from the
// tree as it was read plus the new pages. Following the recorded path, not /Parent keys, keeps
// wrong or missing /Parent and /Count entries from putting the counts in the wrong place.
static bool set_counts(PdfDocument& document, PdfUpdate& update)
{
    std::vector<PdfNode> nodes;
    for (const PdfPage& page : document.pages)
    {
        if (!page.inserted)
        {
            continue;
        }
        for (const PdfNode& node : page.ancestors)
        {
            bool known = false;
            for (const PdfNode& seen : nodes)
            {
                known = known || seen.number == node.number;
            }
            if (!known)
            {
                nodes.push_back(node);
            }
        }
    }

    for (const PdfNode& node : nodes)
    {
        const PdfObject* object = newest_object(document, update, node.number);
        if (object->type != PdfType::DICTIONARY)
        {
            log_error("page tree node %d can't be read; can't count its pages", node.number);
            return false;
        }
        int64_t count = 0;
        for (const PdfPage& page : document.pages)
        {
            count += has_ancestor(page, node.number) ? 1 : 0;
        }
        PdfObject updated = *object;
        pdf_dictionary_set(updated, "Count", pdf_make_int(count));
        pdf_update_replace(update, node.number, node.generation, updated);
    }
    return true;
}

static bool has_ancestor(const PdfPage& page, int number)
{
    for (const PdfNode& node : page.ancestors)
    {
        if (node.number == number)
        {
            return true;
        }
    }
    return false;
}
