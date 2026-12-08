#pragma once

#include <string>

// PDF text strings, ISO 32000-1 §7.9.2.2: PDFDocEncoding bytes, or UTF-16BE with a byte order
// mark (PDF 2.0 also allows UTF-8 with a byte order mark).

// A text string from a PDF as UTF-8, for showing.
std::string pdf_text_to_utf8(const std::string& bytes);

// UTF-8 as a PDF text string: plain bytes when it is printable ASCII, else UTF-16BE.
std::string pdf_text_from_utf8(const std::string& utf8);
