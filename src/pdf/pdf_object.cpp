#include "pdf/pdf_object.hpp"

PdfObject pdf_make_null()
{
    return PdfObject{};
}

PdfObject pdf_make_bool(bool value)
{
    PdfObject object;
    object.type = PdfType::BOOL;
    object.boolean = value;
    return object;
}

PdfObject pdf_make_int(int64_t value)
{
    PdfObject object;
    object.type = PdfType::INT;
    object.integer = value;
    return object;
}

PdfObject pdf_make_real(double value)
{
    PdfObject object;
    object.type = PdfType::REAL;
    object.real = value;
    return object;
}

PdfObject pdf_make_string(std::string_view bytes)
{
    PdfObject object;
    object.type = PdfType::STRING;
    object.text = bytes;
    return object;
}

PdfObject pdf_make_name(std::string_view name)
{
    PdfObject object;
    object.type = PdfType::NAME;
    object.text = name;
    return object;
}

PdfObject pdf_make_array()
{
    PdfObject object;
    object.type = PdfType::ARRAY;
    return object;
}

PdfObject pdf_make_dictionary()
{
    PdfObject object;
    object.type = PdfType::DICTIONARY;
    return object;
}

PdfObject pdf_make_reference(int number, int generation)
{
    PdfObject object;
    object.type = PdfType::REFERENCE;
    object.reference_number = number;
    object.reference_generation = generation;
    return object;
}

const PdfObject* pdf_dictionary_get(const PdfObject& dictionary, std::string_view key)
{
    if (dictionary.type != PdfType::DICTIONARY && dictionary.type != PdfType::STREAM)
    {
        return nullptr;
    }

    for (size_t i = 0; i < dictionary.keys.size(); i++)
    {
        if (dictionary.keys[i] == key)
        {
            return &dictionary.items[i];
        }
    }

    return nullptr;
}

void pdf_dictionary_set(PdfObject& dictionary, std::string_view key, const PdfObject& value)
{
    for (size_t i = 0; i < dictionary.keys.size(); i++)
    {
        if (dictionary.keys[i] == key)
        {
            dictionary.items[i] = value;
            return;
        }
    }

    dictionary.keys.push_back(std::string(key));
    dictionary.items.push_back(value);
}

void pdf_dictionary_remove(PdfObject& dictionary, std::string_view key)
{
    for (size_t i = 0; i < dictionary.keys.size(); i++)
    {
        if (dictionary.keys[i] == key)
        {
            dictionary.keys.erase(dictionary.keys.begin() + (ptrdiff_t)i);
            dictionary.items.erase(dictionary.items.begin() + (ptrdiff_t)i);
            return;
        }
    }
}

bool pdf_is_name(const PdfObject* object, std::string_view name)
{
    return object != nullptr && object->type == PdfType::NAME && object->text == name;
}

bool pdf_get_number(const PdfObject* object, double& out)
{
    if (object == nullptr)
    {
        return false;
    }

    if (object->type == PdfType::INT)
    {
        out = (double)object->integer;
        return true;
    }

    if (object->type == PdfType::REAL)
    {
        out = object->real;
        return true;
    }

    return false;
}

bool pdf_get_int(const PdfObject* object, int64_t& out)
{
    if (object == nullptr || object->type != PdfType::INT)
    {
        return false;
    }

    out = object->integer;
    return true;
}

const char* pdf_type_name(PdfType type)
{
    switch (type)
    {
        case PdfType::NULL_VALUE:
            return "null";
        case PdfType::BOOL:
            return "bool";
        case PdfType::INT:
            return "int";
        case PdfType::REAL:
            return "real";
        case PdfType::STRING:
            return "string";
        case PdfType::NAME:
            return "name";
        case PdfType::ARRAY:
            return "array";
        case PdfType::DICTIONARY:
            return "dict";
        case PdfType::STREAM:
            return "stream";
        case PdfType::REFERENCE:
            return "ref";
    }

    return "unknown";
}
