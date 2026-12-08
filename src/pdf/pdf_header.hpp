#pragma once

#include <cstdint>
#include <vector>

struct PdfVersion
{
    int major = 0;
    int minor = 0;
};

// Finds the "%PDF-M.m" header and reads the version. Readers accept the header anywhere in
// the first 1024 bytes, so this does too. Returns false if there is no valid header.
bool pdf_header_parse(const std::vector<uint8_t>& data, PdfVersion& version);
