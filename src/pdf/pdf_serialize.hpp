#pragma once

#include "pdf/pdf_object.hpp"

#include <string>

// Writes objects as PDF syntax, ISO 32000-1 §7.3.

// Appends object to out. A STREAM is written as its dictionary only; the writer adds the data.
void pdf_serialize(const PdfObject& object, std::string& out);

// Same, but arrays and dictionaries longer than max_items show their first max_items entries
// followed by "...". For dumping large objects readably.
void pdf_serialize_short(const PdfObject& object, size_t max_items, std::string& out);
