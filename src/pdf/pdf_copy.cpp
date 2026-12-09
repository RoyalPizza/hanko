#include "pdf/pdf_copy.hpp"

// Object types that are never copied: following them would copy the whole document.
constexpr const char* NOT_COPIED_TYPES[] = { "Catalog", "Pages", "Page" };

static PdfObject copy_reference(PdfDocument& source, const PdfObject& reference, PdfCopy& copy,
                                PdfUpdate& update);

PdfObject pdf_copy_object(PdfDocument& source, const PdfObject& object, PdfCopy& copy,
                          PdfUpdate& update)
{
    switch (object.type)
    {
        case PdfType::REFERENCE:
            return copy_reference(source, object, copy, update);

        case PdfType::ARRAY:
        case PdfType::DICTIONARY:
        case PdfType::STREAM:
        {
            // Stream data is copied as stored, still encoded; its /Filter comes along.
            PdfObject copied = object;
            for (PdfObject& item : copied.items)
            {
                item = pdf_copy_object(source, item, copy, update);
            }
            return copied;
        }

        case PdfType::NULL_VALUE:
        case PdfType::BOOL:
        case PdfType::INT:
        case PdfType::REAL:
        case PdfType::STRING:
        case PdfType::NAME:
            return object;
    }
    return object;
}

// The copy's number is taken before the object is copied, so references back to it (cycles)
// find it.
static PdfObject copy_reference(PdfDocument& source, const PdfObject& reference, PdfCopy& copy,
                                PdfUpdate& update)
{
    auto found = copy.numbers.find(reference.reference_number);
    if (found != copy.numbers.end())
    {
        return pdf_make_reference(found->second, 0);
    }

    const PdfObject* target = pdf_document_get(source, reference.reference_number);
    if (pdf_is_null(target))
    {
        return pdf_make_null();
    }
    for (const char* type : NOT_COPIED_TYPES)
    {
        if (pdf_is_name(pdf_dictionary_get(*target, "Type"), type))
        {
            return pdf_make_null();
        }
    }

    int number = pdf_update_add(update, pdf_make_null());
    size_t index = update.objects.size() - 1;
    copy.numbers[reference.reference_number] = number;
    PdfObject copied = pdf_copy_object(source, *target, copy, update);
    update.objects[index].object = copied;
    return pdf_make_reference(number, 0);
}
