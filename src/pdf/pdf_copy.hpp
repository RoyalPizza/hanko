#pragma once

#include "pdf/pdf_document.hpp"
#include "pdf/pdf_object.hpp"
#include "pdf/pdf_writer.hpp"

#include <unordered_map>
#include <utility>
#include <vector>

// Copies objects from one PDF into another: each indirect object reached through references
// becomes a new object of the update, once, with every reference renumbered.

struct PdfCopy
{
    std::unordered_map<int, int> numbers; // source object number -> its copy's number
    // Objects numbered but not copied yet: source number, index in update.objects. A work list
    // rather than recursion, so a long chain of references can't overflow the stack.
    std::vector<std::pair<int, size_t>> pending;
};

// object with every reference it holds (directly or through the objects they lead to)
// replaced by a reference to a copy added to update. References to the catalog, the page tree
// and pages become null, so a copy never drags in the rest of the document.
PdfObject pdf_copy_object(PdfDocument& source, const PdfObject& object, PdfCopy& copy,
                          PdfUpdate& update);
