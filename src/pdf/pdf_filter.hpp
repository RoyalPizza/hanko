#pragma once

#include "pdf/pdf_object.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

// Stream filters, ISO 32000-1 §7.4: FlateDecode and LZWDecode with predictors, ASCIIHexDecode,
// ASCII85Decode, RunLengthDecode, and DCTDecode (JPEG) for images. Others (CCITT, JBIG2, JPX,
// Crypt) report "unsupported" so we notice when a file needs one.

enum class PdfFilterResult
{
    OK,
    DAMAGED,     // decoded with errors; out holds what could be recovered
    UNSUPPORTED, // filter not implemented
    FAILED,
};

// Applies one filter. parameters is the resolved /DecodeParms dictionary for it, or nullptr.
PdfFilterResult pdf_filter_apply(std::string_view filter, const PdfObject* parameters,
                                 const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
