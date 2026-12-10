#include "cli/tests.hpp"

#include "compress/checksum.hpp"
#include "compress/deflate.hpp"
#include "compress/inflate.hpp"
#include "log.hpp"
#include "pdf/pdf_document.hpp"
#include "pdf/pdf_filter.hpp"
#include "pdf/pdf_lexer.hpp"
#include "pdf/pdf_object.hpp"
#include "pdf/pdf_pages.hpp"
#include "pdf/pdf_parser.hpp"
#include "pdf/pdf_serialize.hpp"
#include "pdf/pdf_writer.hpp"
#include "render/geometry.hpp"
#include "render/pdf_render.hpp"
#include "render/stroke.hpp"
#include "ini.hpp"
#include "pdf/pdf_date.hpp"
#include "recent.hpp"
#include "settings.hpp"
#include "stamp/markup.hpp"
#include "image/jpeg.hpp"
#include "stamp/snapshot.hpp"
#include "stamp/stamp.hpp"

#include <ctime>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct TestRun
{
    int checks = 0;
    int failures = 0;
};

// A PDF assembled in memory, remembering where each object starts.
struct TestPdf
{
    std::string text;
    std::vector<size_t> offsets; // by object number
};

// A 16x16 baseline JPEG (4:2:0): red, green, blue and white quadrants. Made once with an
// image editor for this test.
constexpr uint8_t QUADRANT_JPEG[] = {
    0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02,
    0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x04, 0x03, 0x02, 0x02, 0x02, 0x02, 0x05, 0x04,
    0x04, 0x03, 0x04, 0x06, 0x05, 0x06, 0x06, 0x06, 0x05, 0x06, 0x06, 0x06, 0x07, 0x09, 0x08, 0x06,
    0x07, 0x09, 0x07, 0x06, 0x06, 0x08, 0x0B, 0x08, 0x09, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x06, 0x08,
    0x0B, 0x0C, 0x0B, 0x0A, 0x0C, 0x09, 0x0A, 0x0A, 0x0A, 0xFF, 0xDB, 0x00, 0x43, 0x01, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x05, 0x03, 0x03, 0x05, 0x0A, 0x07, 0x06, 0x07, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0xFF, 0xC0,
    0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
    0x01, 0xFF, 0xC4, 0x00, 0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
    0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
    0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23,
    0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17,
    0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
    0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
    0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1,
    0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xC4, 0x00, 0x1F, 0x01, 0x00, 0x03,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x11, 0x00,
    0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
    0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
    0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15,
    0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27,
    0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
    0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
    0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4,
    0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2,
    0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
    0xFA, 0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00, 0xF8,
    0xBE, 0xBF, 0x4A, 0x2B, 0xF0, 0x6E, 0xBF, 0xB8, 0x8A, 0x3E, 0x93, 0x1F, 0x41, 0x9F, 0xF8, 0x87,
    0x1F, 0xD9, 0x5F, 0xF1, 0x90, 0x7B, 0x7F, 0x6F, 0xED, 0xFF, 0x00, 0xE6, 0x13, 0x93, 0x97, 0x93,
    0xD8, 0xFF, 0x00, 0xD4, 0x4C, 0xEF, 0x7E, 0x7F, 0x2B, 0x5B, 0xAD, 0xF4, 0x5F, 0x4C, 0x1E, 0x25,
    0xFF, 0x00, 0x89, 0xD1, 0xFE, 0xC4, 0xFD, 0xD7, 0xF6, 0x57, 0xF6, 0x57, 0xD6, 0x7E, 0xD7, 0xD6,
    0xBD, 0xAF, 0xD6, 0xBE, 0xAF, 0xE5, 0x87, 0xE4, 0xE4, 0xFA, 0xBF, 0xF7, 0xF9, 0xB9, 0xFE, 0xCF,
    0x2F, 0xBD, 0xFF, 0xD9,
};

// The same image saved as a progressive JPEG (several scans per component).
constexpr uint8_t QUADRANT_PROGRESSIVE_JPEG[] = {
    0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02,
    0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x04, 0x03, 0x02, 0x02, 0x02, 0x02, 0x05, 0x04,
    0x04, 0x03, 0x04, 0x06, 0x05, 0x06, 0x06, 0x06, 0x05, 0x06, 0x06, 0x06, 0x07, 0x09, 0x08, 0x06,
    0x07, 0x09, 0x07, 0x06, 0x06, 0x08, 0x0B, 0x08, 0x09, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x06, 0x08,
    0x0B, 0x0C, 0x0B, 0x0A, 0x0C, 0x09, 0x0A, 0x0A, 0x0A, 0xFF, 0xDB, 0x00, 0x43, 0x01, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x05, 0x03, 0x03, 0x05, 0x0A, 0x07, 0x06, 0x07, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0xFF, 0xC2,
    0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
    0x01, 0xFF, 0xC4, 0x00, 0x16, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x07, 0x09, 0xFF, 0xC4, 0x00, 0x15, 0x01, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x10, 0x03, 0x10, 0x00, 0x00, 0x01, 0x8B, 0xA5,
    0x01, 0xBB, 0x88, 0x9F, 0xFF, 0xC4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01,
    0x00, 0x01, 0x05, 0x02, 0x1F, 0xFF, 0xC4, 0x00, 0x1F, 0x11, 0x00, 0x02, 0x01, 0x02, 0x07, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x11, 0x13, 0x14, 0x05, 0x41, 0x07,
    0x12, 0x17, 0x21, 0x22, 0x61, 0x73, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x03, 0x01, 0x01, 0x3F, 0x01,
    0xC6, 0x0A, 0x96, 0xB4, 0x42, 0xE3, 0x16, 0x2B, 0x2E, 0xDC, 0xCD, 0x5F, 0x98, 0x0B, 0xEC, 0x9B,
    0x0D, 0xFF, 0x00, 0xFF, 0xC4, 0x00, 0x1E, 0x11, 0x00, 0x01, 0x02, 0x07, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x12, 0x07, 0x11, 0x00, 0x01, 0x14, 0x16, 0x25,
    0x43, 0x51, 0x63, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x02, 0x01, 0x01, 0x3F, 0x01, 0x53, 0x10, 0xCB,
    0x72, 0x97, 0x20, 0x66, 0x7A, 0x99, 0x98, 0x3D, 0x27, 0xD8, 0xFF, 0xC4, 0x00, 0x14, 0x10, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20,
    0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x06, 0x3F, 0x02, 0x1F, 0xFF, 0xC4, 0x00, 0x14, 0x10,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x20, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3F, 0x21, 0x1F, 0xFF, 0xDA, 0x00, 0x0C,
    0x03, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x00, 0x00, 0x10, 0x07, 0xFF, 0xC4, 0x00, 0x16, 0x11,
    0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x51, 0xF0, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x03, 0x01, 0x01, 0x3F, 0x10, 0xBF, 0xC8, 0x86,
    0xA3, 0xFF, 0xC4, 0x00, 0x19, 0x11, 0x01, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x11, 0x21, 0x41, 0x61, 0x71, 0xF0, 0xFF, 0xDA, 0x00, 0x08,
    0x01, 0x02, 0x01, 0x01, 0x3F, 0x10, 0xE3, 0x7D, 0x67, 0x75, 0x0B, 0x63, 0xFF, 0xC4, 0x00, 0x14,
    0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x20, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3F, 0x10, 0x1F, 0xFF, 0xD9,
};

static void check(TestRun& run, bool ok, const char* what);
static std::vector<uint8_t> to_bytes(const std::string& text);
static bool bytes_equal(const std::vector<uint8_t>& bytes, const std::string& text);
static void test_adler32(TestRun& run);
static void test_inflate_vectors(TestRun& run);
static void test_deflate_round_trip(TestRun& run);
static void test_lexer(TestRun& run);
static void test_parser(TestRun& run);
static void test_serialize_round_trip(TestRun& run);
static void test_png_predictor(TestRun& run);
static void test_filters(TestRun& run);
static bool filter_gives(const char* filter, const std::vector<uint8_t>& in,
                         const std::string& expected);
static void test_classic_document(TestRun& run);
static void test_xref_stream_document(TestRun& run);
static void test_broken_xref(TestRun& run);
static void test_update(TestRun& run, const std::string& pdf, bool expect_xref_stream,
                        const char* name);
static std::string build_classic_pdf();
static std::string build_xref_stream_pdf(bool hybrid);
static void test_hybrid_document(TestRun& run);
static void test_stale_xref_entry(TestRun& run);
static void test_render(TestRun& run);
static std::string build_page_pdf(const std::string& content, int rotate,
                                  const std::string& form_content);
static void test_render_review_fixes(TestRun& run);
static void test_stamps(TestRun& run);
static void test_markup_write(TestRun& run);
static void test_lines_and_stamps(TestRun& run);
static void test_signature_stamp(TestRun& run);
static void test_insert_pages(TestRun& run);
static void test_stamps_export(TestRun& run);
static void test_recent_files(TestRun& run);
static void test_insert_pages_broken_tree(TestRun& run);
static void test_markup_resize(TestRun& run);
static void test_snapshots(TestRun& run);
static void test_images(TestRun& run);
static void test_substitute_fonts(TestRun& run);
static void test_hostile_files(TestRun& run);
static bool pixel_near(const Bitmap& bitmap, int x, int y, int r, int g, int b);
static bool sample_near(const JpegImage& image, int x, int y, int r, int g, int b);
static void finish_test_pdf(TestPdf& pdf);
static bool rect_size(const PdfObject* rect, double& width, double& height);
static int count_ink(const Bitmap& bitmap, int x0, int y0, int x1, int y1);
static bool pixel_is(const Bitmap& bitmap, int x, int y, uint8_t r, uint8_t g, uint8_t b);
static void pdf_begin(TestPdf& pdf);
static void pdf_add_object(TestPdf& pdf, int number, const std::string& body);
static void pdf_add_stream(TestPdf& pdf, int number, const std::string& dictionary,
                           const std::vector<uint8_t>& data);
static void put_big_endian(std::vector<uint8_t>& out, uint64_t value, int width);

int tests_run()
{
    TestRun run;
    test_adler32(run);
    test_inflate_vectors(run);
    test_deflate_round_trip(run);
    test_lexer(run);
    test_parser(run);
    test_serialize_round_trip(run);
    test_png_predictor(run);
    test_filters(run);
    test_classic_document(run);
    test_xref_stream_document(run);
    test_broken_xref(run);
    test_hybrid_document(run);
    test_stale_xref_entry(run);
    test_render(run);
    test_render_review_fixes(run);
    test_stamps(run);
    test_markup_write(run);
    test_lines_and_stamps(run);
    test_signature_stamp(run);
    test_insert_pages(run);
    test_stamps_export(run);
    test_recent_files(run);
    test_markup_resize(run);
    test_snapshots(run);
    test_images(run);
    test_substitute_fonts(run);
    test_hostile_files(run);
    test_update(run, build_classic_pdf(), false, "update (xref table)");
    test_update(run, build_xref_stream_pdf(false), true, "update (xref stream)");
    test_update(run, build_xref_stream_pdf(true), false, "update (hybrid)");

    log_info("%d checks, %d failed", run.checks, run.failures);
    return run.failures;
}

static void check(TestRun& run, bool ok, const char* what)
{
    run.checks++;
    if (!ok)
    {
        run.failures++;
        log_error("FAILED: %s", what);
    }
}

static std::vector<uint8_t> to_bytes(const std::string& text)
{
    return std::vector<uint8_t>(text.begin(), text.end());
}

static bool bytes_equal(const std::vector<uint8_t>& bytes, const std::string& text)
{
    return bytes.size() == text.size() && memcmp(bytes.data(), text.data(), text.size()) == 0;
}

static void test_adler32(TestRun& run)
{
    // RFC 1950's algorithm; "Wikipedia" is the well-known example value.
    const char* text = "Wikipedia";
    check(run, checksum_adler32(1, (const uint8_t*)text, strlen(text)) == 0x11E60398,
          "adler32 of Wikipedia");
    check(run, checksum_adler32(1, nullptr, 0) == 1, "adler32 of nothing");
}

// Reference data made by zlib (Python's zlib module), one per Deflate block type.
static void test_inflate_vectors(TestRun& run)
{
    const uint8_t fixed[] = { 0x78, 0xDA, 0xCB, 0x48, 0xCD, 0xC9, 0xC9, 0x57,
                              0xC8, 0x40, 0x27, 0x01, 0x68, 0x03, 0x08, 0xB1 };
    std::vector<uint8_t> out;
    check(run, inflate_zlib(fixed, sizeof(fixed), out), "inflate fixed block");
    check(run, bytes_equal(out, "hello hello hello hello"), "inflate fixed block output");

    const uint8_t stored[] = { 0x78, 0x01, 0x01, 0x0A, 0x00, 0xF5, 0xFF, 0x61, 0x62, 0x63, 0x64,
                               0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x15, 0x86, 0x03, 0xF8 };
    check(run, inflate_zlib(stored, sizeof(stored), out), "inflate stored block");
    check(run, bytes_equal(out, "abcdefghij"), "inflate stored block output");

    const uint8_t dynamic[] = {
        0x78, 0xDA, 0xA5, 0xD5, 0xC9, 0x11, 0xC2, 0x50, 0x0C, 0x04, 0xD1, 0x3B, 0x51, 0x28, 0x02,
        0xCA, 0xD2, 0x78, 0x25, 0x06, 0x27, 0xC1, 0x62, 0xC0, 0x2C, 0xFE, 0x60, 0x30, 0x5B, 0xF4,
        0x14, 0xA4, 0xD0, 0x67, 0x55, 0xDF, 0x5E, 0x8D, 0xDA, 0x7E, 0xE8, 0x2C, 0x5B, 0xD8, 0x7D,
        0xDF, 0xD9, 0x75, 0xEA, 0xD7, 0x47, 0x5B, 0x8D, 0xE9, 0x39, 0xD8, 0x36, 0xBD, 0xEC, 0x30,
        0x9D, 0x2F, 0x37, 0x4B, 0x8F, 0x6E, 0xFC, 0x9F, 0x4F, 0xCB, 0xCF, 0xDB, 0x36, 0x69, 0x37,
        0xB7, 0xCC, 0x43, 0x79, 0x51, 0x56, 0x75, 0x33, 0x6B, 0x7F, 0xBD, 0xC3, 0x3E, 0x60, 0x2F,
        0xD8, 0xE7, 0xB0, 0x2F, 0x60, 0x5F, 0xC2, 0xBE, 0x82, 0x7D, 0x0D, 0xFB, 0x86, 0xFA, 0xC1,
        0x00, 0xA9, 0x40, 0xA7, 0x04, 0x9D, 0x1A, 0x74, 0x8A, 0xD0, 0xA9, 0x42, 0xA7, 0x0C, 0x9D,
        0x3A, 0x74, 0x0A, 0xD1, 0xA9, 0xC4, 0xA0, 0x12, 0x03, 0x6F, 0x21, 0x95, 0x18, 0x54, 0x62,
        0x50, 0x89, 0x41, 0x25, 0x06, 0x95, 0x18, 0x54, 0x62, 0x50, 0x89, 0x41, 0x25, 0x8A, 0x4A,
        0x14, 0x95, 0x28, 0xFC, 0x96, 0xA9, 0x44, 0x51, 0x89, 0xA2, 0x12, 0x45, 0x25, 0x8A, 0x4A,
        0x14, 0x95, 0x28, 0x20, 0xF1, 0x0B, 0x37, 0xD5, 0x3D, 0x3E,
    };
    std::string expected;
    char line[128];
    for (int i = 0; i < 40; i++)
    {
        snprintf(line, sizeof(line),
                 "Line %d: the quick brown fox jumps over the lazy dog. 0123456789\n", i);
        expected += line;
    }
    check(run, inflate_zlib(dynamic, sizeof(dynamic), out), "inflate dynamic block");
    check(run, bytes_equal(out, expected), "inflate dynamic block output");

    // Truncated data fails but keeps what was decoded.
    check(run, !inflate_zlib(dynamic, sizeof(dynamic) / 2, out), "inflate truncated data fails");
    check(run, !out.empty() && out.size() < expected.size(),
          "inflate truncated data keeps a prefix");

    // A wrong checksum is reported.
    uint8_t bad_checksum[sizeof(fixed)];
    memcpy(bad_checksum, fixed, sizeof(fixed));
    bad_checksum[sizeof(fixed) - 1] ^= 0xFF;
    check(run, !inflate_zlib(bad_checksum, sizeof(bad_checksum), out),
          "inflate detects a bad checksum");
}

static void test_deflate_round_trip(TestRun& run)
{
    std::vector<std::vector<uint8_t>> inputs;
    inputs.push_back({});
    inputs.push_back(to_bytes("a"));
    inputs.push_back(std::vector<uint8_t>(1000, 'a'));
    inputs.push_back(
        to_bytes("q Q 0 0 m 10 10 l S q Q 0 0 m 10 10 l S BT /F1 12 Tf (Hello) Tj ET"));

    // Pseudo-random bytes: no matches, all literals, longer than the window.
    std::vector<uint8_t> noise(100000);
    uint32_t seed = 12345;
    for (uint8_t& byte : noise)
    {
        seed = seed * 1103515245u + 12345u;
        byte = (uint8_t)(seed >> 16);
    }
    inputs.push_back(noise);

    // Repeats far apart, to exercise long distances.
    std::vector<uint8_t> spaced;
    for (int i = 0; i < 3; i++)
    {
        spaced.insert(spaced.end(), noise.begin(), noise.begin() + 20000);
    }
    inputs.push_back(spaced);

    for (size_t i = 0; i < inputs.size(); i++)
    {
        std::vector<uint8_t> compressed;
        std::vector<uint8_t> decompressed;
        deflate_zlib(inputs[i].data(), inputs[i].size(), compressed);
        bool ok = inflate_zlib(compressed.data(), compressed.size(), decompressed) &&
                  decompressed == inputs[i];
        char what[64];
        snprintf(what, sizeof(what), "deflate round trip, input %zu", i);
        check(run, ok, what);
    }

    std::vector<uint8_t> compressed;
    deflate_zlib(inputs[2].data(), inputs[2].size(), compressed);
    check(run, compressed.size() < 50, "deflate compresses a run");
}

static void test_lexer(TestRun& run)
{
    std::string text = "123 -4.5 .5 +7 (a\\(b\\)c\\n\\101) <48 65 6C6C6F> <414> /A#20B true "
                       "% comment\n[ ] << >> 1 0 R {";
    PdfLexer lexer;
    pdf_lexer_init(lexer, (const uint8_t*)text.data(), text.size(), 0);
    PdfToken token;

    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::INTEGER &&
              token.integer == 123,
          "lex integer");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::REAL && token.real == -4.5,
          "lex negative real");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::REAL && token.real == 0.5,
          "lex real without leading digit");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::INTEGER &&
              token.integer == 7,
          "lex integer with plus sign");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::STRING &&
              token.text == "a(b)c\nA",
          "lex literal string escapes");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::STRING &&
              token.text == "Hello",
          "lex hex string with spaces");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::STRING && token.text == "A@",
          "lex odd hex string");
    check(run,
          pdf_lexer_next(lexer, token) && token.type == PdfTokenType::NAME && token.text == "A B",
          "lex name escape");
    check(run, pdf_lexer_next(lexer, token) && pdf_token_is_keyword(token, "true"), "lex keyword");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::ARRAY_BEGIN,
          "lex comment skipped, array begin");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::ARRAY_END,
          "lex array end");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::DICTIONARY_BEGIN,
          "lex dict begin");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::DICTIONARY_END,
          "lex dict end");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::INTEGER,
          "lex ref number");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::INTEGER,
          "lex ref generation");
    check(run, pdf_lexer_next(lexer, token) && pdf_token_is_keyword(token, "R"), "lex R");
    check(run, pdf_lexer_next(lexer, token) && token.type == PdfTokenType::PROC_BEGIN,
          "lex brace");
    check(run, !pdf_lexer_next(lexer, token) && token.type == PdfTokenType::END, "lex end");

    // Nested parentheses need no escaping.
    std::string nested = "(a(b)c)";
    pdf_lexer_init(lexer, (const uint8_t*)nested.data(), nested.size(), 0);
    check(run, pdf_lexer_next(lexer, token) && token.text == "a(b)c", "lex nested parentheses");
}

static void test_parser(TestRun& run)
{
    std::string text = "<< /Type /Page /Kids [1 0 R 2 0 R] /Count 2 /Box [0 0 612.5 792] /Empty "
                       "<< >> /Name (x) >>";
    PdfLexer lexer;
    pdf_lexer_init(lexer, (const uint8_t*)text.data(), text.size(), 0);
    PdfObject object;
    check(run, pdf_parse_object(lexer, object) && object.type == PdfType::DICTIONARY,
          "parse dict");
    check(run, pdf_is_name(pdf_dictionary_get(object, "Type"), "Page"), "parse name value");

    const PdfObject* kids = pdf_dictionary_get(object, "Kids");
    check(run,
          kids != nullptr && kids->type == PdfType::ARRAY && kids->items.size() == 2 &&
              kids->items[1].type == PdfType::REFERENCE && kids->items[1].reference_number == 2,
          "parse array of references");

    const PdfObject* box = pdf_dictionary_get(object, "Box");
    double value = 0.0;
    check(run,
          box != nullptr && box->items.size() == 4 && pdf_get_number(&box->items[2], value) &&
              value == 612.5,
          "parse numbers in array");

    // "1 0 obj" with a stream.
    std::string indirect = "7 0 obj\n<< /Length 5 >>\nstream\r\nhello\nendstream\nendobj";
    pdf_lexer_init(lexer, (const uint8_t*)indirect.data(), indirect.size(), 0);
    int number = 0;
    int generation = 0;
    size_t stream_start = 0;
    check(run,
          pdf_parse_indirect(lexer, number, generation, object, stream_start) && number == 7 &&
              object.type == PdfType::STREAM && indirect.compare(stream_start, 5, "hello") == 0,
          "parse indirect stream object");
}

static void test_serialize_round_trip(TestRun& run)
{
    std::string text =
        "<</Type/Annot/Rect[1.5 -2 3 0.25]/T(Joe \\(x\\))/Bin<00FF>/Ref 4 0 R/N null"
        "/B true/Weird#20Name 1/Sub<</A[]>>>>";
    PdfLexer lexer;
    pdf_lexer_init(lexer, (const uint8_t*)text.data(), text.size(), 0);
    PdfObject object;
    check(run, pdf_parse_object(lexer, object), "serialize: parse input");

    std::string first;
    pdf_serialize(object, first);
    pdf_lexer_init(lexer, (const uint8_t*)first.data(), first.size(), 0);
    PdfObject again;
    std::string second;
    check(run, pdf_parse_object(lexer, again), "serialize: parse output");
    pdf_serialize(again, second);
    check(run, first == second, "serialize round trip is stable");
    check(run, first.find("/Weird#20Name 1") != std::string::npos, "serialize escapes names");
    check(run, first.find("<00FF>") != std::string::npos, "serialize binary strings as hex");

    std::string precise;
    pdf_serialize(pdf_make_real(595.27559055), precise);
    check(run, precise == "595.27559055", "serialize keeps real precision");
    std::string tiny;
    pdf_serialize(pdf_make_real(0.0000001), tiny);
    check(run, tiny == "0.0000001", "serialize keeps small reals");
}

// The text filters, LZW and run-length, with known encodings: §7.4.4.2's LZW example,
// ASCII85 from a reference encoder.
static void test_filters(TestRun& run)
{
    check(run, filter_gives("ASCIIHexDecode", to_bytes("48 65 6c6C 6F>"), "Hello"),
          "filter: ASCIIHex with spaces and mixed case");
    check(run, filter_gives("AHx", to_bytes("417>"), "A\x70"), "filter: ASCIIHex odd last digit");
    check(run, filter_gives("ASCII85Decode", to_bytes("87cURD]j7BEbo80+T~>"), "Hello world!!"),
          "filter: ASCII85 with a short last group");
    check(run, filter_gives("A85", to_bytes("z~>"), std::string(4, '\0')), "filter: ASCII85 z");
    const uint8_t lzw[] = { 0x80, 0x0B, 0x60, 0x50, 0x22, 0x0C, 0x0C, 0x85, 0x01 };
    check(run,
          filter_gives("LZWDecode", std::vector<uint8_t>(lzw, lzw + sizeof(lzw)),
                       "\x2D\x2D\x2D\x2D\x2D\x41\x2D\x2D\x2D\x42"),
          "filter: LZW (the spec's example)");
    const uint8_t run_length[] = { 2, 'a', 'b', 'c', 254, 'x', 128 };
    check(run,
          filter_gives("RunLengthDecode",
                       std::vector<uint8_t>(run_length, run_length + sizeof(run_length)),
                       "abcxxx"),
          "filter: run-length");
    std::vector<uint8_t> out;
    check(run,
          pdf_filter_apply("ASCII85Decode", nullptr, to_bytes("87cU\x01"), out) ==
              PdfFilterResult::FAILED,
          "filter: ASCII85 junk is refused, not a crash");
}

static bool filter_gives(const char* filter, const std::vector<uint8_t>& in,
                         const std::string& expected)
{
    std::vector<uint8_t> out;
    PdfFilterResult result = pdf_filter_apply(filter, nullptr, in, out);
    return result == PdfFilterResult::OK && bytes_equal(out, expected);
}

static void test_png_predictor(TestRun& run)
{
    // Two rows of 3 bytes: [1 2 3] stored with Up (filter 2), [4 5 6] with Sub (filter 1).
    std::vector<uint8_t> encoded = { 2, 1, 2, 3, 1, 4, 1, 1 };
    std::vector<uint8_t> compressed;
    deflate_zlib(encoded.data(), encoded.size(), compressed);

    PdfObject parameters = pdf_make_dictionary();
    pdf_dictionary_set(parameters, "Predictor", pdf_make_int(12));
    pdf_dictionary_set(parameters, "Columns", pdf_make_int(3));

    std::vector<uint8_t> out;
    PdfFilterResult result = pdf_filter_apply("FlateDecode", &parameters, compressed, out);
    std::vector<uint8_t> expected = { 1, 2, 3, 4, 5, 6 };
    check(run, result == PdfFilterResult::OK && out == expected, "PNG predictor Up and Sub");
}

static void test_classic_document(TestRun& run)
{
    std::string pdf = build_classic_pdf();
    PdfDocument document;
    document.data = to_bytes(pdf);
    check(run, pdf_document_load(document), "classic: loads");
    check(run, !document.repaired && !document.last_xref_is_stream,
          "classic: xref table, not repaired");
    check(run, document.pages.size() == 1, "classic: one page");
    if (document.pages.size() != 1)
    {
        return;
    }

    const PdfPage& page = document.pages[0];
    check(run, page.media_box[2] == 200.0 && page.media_box[3] == 100.0,
          "classic: media box inherited");
    check(run, page.rotate == 90, "classic: rotate");

    const PdfObject* content = pdf_document_get(document, 4);
    std::vector<uint8_t> decoded;
    check(run,
          content->type == PdfType::STREAM &&
              pdf_document_decode_stream(document, *content, decoded) &&
              bytes_equal(decoded, "0 0 m 10 10 l S"),
          "classic: content stream");
}

static void test_xref_stream_document(TestRun& run)
{
    PdfDocument document;
    document.data = to_bytes(build_xref_stream_pdf(false));
    check(run, pdf_document_load(document), "xref stream: loads");
    check(run, !document.repaired && document.last_xref_is_stream,
          "xref stream: detected, not repaired");
    check(run, document.pages.size() == 1, "xref stream: page found through object stream");

    const PdfObject* catalog = pdf_document_get(document, 1);
    check(run, pdf_is_name(pdf_dictionary_get(*catalog, "Type"), "Catalog"),
          "xref stream: catalog from object stream");
    check(run,
          document.xref.size() == 7 && document.xref[3].type == PdfXrefType::COMPRESSED &&
              document.xref[3].stream_number == 5 && document.xref[3].stream_index == 2,
          "xref stream: compressed entry decoded");
}

static void test_broken_xref(TestRun& run)
{
    // Ten extra bytes after the header shift every object, so all xref offsets are wrong.
    std::string pdf = build_classic_pdf();
    pdf.insert(9, "          ");

    PdfDocument document;
    document.data = to_bytes(pdf);
    log_info("the next warnings are expected (broken xref test)");
    check(run, pdf_document_load(document), "broken xref: loads anyway");
    check(run, document.repaired, "broken xref: marked repaired");
    check(run, document.pages.size() == 1 && document.pages[0].rotate == 90,
          "broken xref: page found");

    PdfUpdate update;
    pdf_update_init(document, update);
    std::vector<uint8_t> out;
    log_info("the next error is expected (no appending to a repaired file)");
    check(run, !pdf_update_write(document, update, out), "broken xref: writer refuses");
}

static void test_hybrid_document(TestRun& run)
{
    PdfDocument document;
    document.data = to_bytes(build_xref_stream_pdf(true));
    check(run, pdf_document_load(document), "hybrid: loads");
    check(run, !document.repaired && !document.last_xref_is_stream, "hybrid: table, not repaired");
    check(run, document.xref.size() == 7 && document.xref[1].type == PdfXrefType::COMPRESSED,
          "hybrid: /XRefStm entry replaces the table's free entry");
    check(run, document.pages.size() == 1, "hybrid: page found through object stream");
}

// One wrong offset is fixed by scanning, without treating the whole file as damaged.
static void test_stale_xref_entry(TestRun& run)
{
    std::string pdf = build_classic_pdf();
    // Entry lines are 20 bytes; object 4's line comes after "xref", "0 5" and objects 0-3.
    size_t table = pdf.find("xref\n0 ");
    size_t entries = pdf.find('\n', pdf.find('\n', table) + 1) + 1;
    pdf.replace(entries + 4 * 20, 10, "0000000001");

    PdfDocument document;
    document.data = to_bytes(pdf);
    log_info("the next warning is expected (stale xref entry test)");
    check(run, pdf_document_load(document), "stale entry: loads");
    check(run, !document.repaired, "stale entry: not treated as damaged");
    const PdfObject* content = pdf_document_get(document, 4);
    check(run, content->type == PdfType::STREAM, "stale entry: object found by scanning");
}

// A red rectangle and a blue vertical line on a 100 x 100 point page, rendered at 72 dpi (one
// pixel per point), upright and rotated.
static void test_render(TestRun& run)
{
    std::string content = "1 0 0 rg 10 20 50 30 re f 0 0 1 RG 4 w 80 10 m 80 90 l S";

    PdfDocument upright;
    upright.data = to_bytes(build_page_pdf(content, 0, ""));
    check(run, pdf_document_load(upright), "render: page loads");
    RenderCache cache;
    Bitmap bitmap;
    pdf_render_page(upright, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, bitmap);
    check(run, bitmap.width == 100 && bitmap.height == 100, "render: bitmap size");
    // y is flipped: user y 35 is pixel row 100 - 35 = 65.
    check(run, pixel_is(bitmap, 35, 65, 255, 0, 0), "render: inside the rectangle is red");
    check(run, pixel_is(bitmap, 5, 5, 255, 255, 255), "render: outside is white");
    check(run, pixel_is(bitmap, 80, 50, 0, 0, 255), "render: stroke is blue");
    check(run, pixel_is(bitmap, 85, 50, 255, 255, 255), "render: stroke is 4 points wide");

    // Rotate 90 (clockwise): user (x, y) lands on pixel (y, x).
    PdfDocument rotated;
    rotated.data = to_bytes(build_page_pdf(content, 90, ""));
    check(run, pdf_document_load(rotated), "render: rotated page loads");
    RenderCache rotated_cache;
    pdf_render_page(rotated, rotated_cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, bitmap);
    check(run, pixel_is(bitmap, 35, 35, 255, 0, 0), "render: rotated rectangle");
    check(run, pixel_is(bitmap, 35, 65, 255, 255, 255), "render: rotated outside");
    check(run, pixel_is(bitmap, 50, 80, 0, 0, 255), "render: rotated stroke");

    // Rendering a region gives the same pixels as the full page, shifted.
    Bitmap region;
    pdf_render_page(upright, cache, 0, 72.0, IntRect{ 30, 60, 40, 70 }, true, region);
    check(run, region.width == 10 && region.height == 10 && pixel_is(region, 5, 5, 255, 0, 0),
          "render: region");

    int width = 0;
    int height = 0;
    pdf_render_page_size(rotated.pages[0], 144.0, width, height);
    check(run, width == 200 && height == 200, "render: page size at 144 dpi");
}

static void test_render_review_fixes(TestRun& run)
{
    // A form whose content pops more than it pushed must not escape its BBox clip or change the
    // page's state afterwards.
    std::string content = "q /Fm0 Do Q 0 1 0 rg 60 60 10 10 re f";
    std::string form = "Q Q 0 0 1 rg 0 0 100 100 re f";
    PdfDocument document;
    document.data = to_bytes(build_page_pdf(content, 0, form));
    check(run, pdf_document_load(document), "form: page loads");
    RenderCache cache;
    Bitmap bitmap;
    pdf_render_page(document, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, bitmap);
    check(run, pixel_is(bitmap, 25, 75, 0, 0, 255), "form: draws inside its BBox");
    check(run, pixel_is(bitmap, 75, 75, 255, 255, 255), "form: extra Q can't escape the BBox");
    check(run, pixel_is(bitmap, 65, 35, 0, 255, 0), "form: page state intact after the form");

    // [3] 3 d: an odd array repeats (3 on, 3 off) and a phase of 3 starts in the gap.
    StrokeStyle style;
    style.width = 1.0;
    style.dashes = { 3.0 };
    style.dash_phase = 3.0;
    FlatPath line;
    line.points = { { 0.0, 0.0 }, { 12.0, 0.0 } };
    std::vector<FlatPath> polygons;
    stroke_polylines({ line }, style, 0.1, polygons);
    double first_x = 1e9;
    for (const Point& p : polygons.empty() ? std::vector<Point>{} : polygons[0].points)
    {
        first_x = p.x < first_x ? p.x : first_x;
    }
    check(run, polygons.size() == 2 && first_x > 2.9 && first_x < 3.1,
          "dash: odd array with phase starts in a gap");

    Matrix stretched = { 100.0, 0.0, 0.0, 0.01, 0.0, 0.0 };
    double smallest = matrix_min_scale(stretched);
    check(run, smallest > 0.0099 && smallest < 0.0101, "matrix: smallest scale");
}

// INI parsing, stamp templates, date formats.
static void test_stamps(TestRun& run)
{
    IniFile ini;
    ini_parse("\xEF\xBB\xBF; comment\n[stamp]\nname = A\n[markup]\nkind = ink\n"
              "stroke = 0 0 1 1\nstroke = 0.5 0.5\r\n[stamp]\nname = B ; trailing comment\n",
              ini);
    check(run, ini.sections.size() == 3 && ini_get(ini, 2, "name", "") == "B",
          "ini: byte order mark, comments, repeated sections");

    std::vector<Stamp> stamps;
    check(run,
          stamps_from_ini(ini, stamps) && stamps.size() == 2 && stamps[0].markups.size() == 1 &&
              stamps[0].markups[0].strokes.size() == 2 &&
              stamps[0].markups[0].strokes[1].size() == 1 && stamps[1].markups.empty(),
          "stamps: markups belong to the stamp before them, repeated stroke keys");

    std::vector<Stamp> defaults;
    stamps_default(defaults);
    IniFile written;
    stamps_to_ini(defaults, written);
    IniFile reread;
    ini_parse(ini_format(written), reread);
    std::vector<Stamp> again;
    check(run,
          stamps_from_ini(reread, again) && again.size() == defaults.size() &&
              again[0].name == "Check mark" && again[0].markups[0].kind == MarkupKind::INK &&
              again[0].markups[0].strokes[0].size() == 3,
          "stamps: round trip of the defaults");

    struct tm moment = {};
    moment.tm_year = 2026 - 1900;
    moment.tm_mon = 11;
    moment.tm_mday = 8;
    moment.tm_hour = 9;
    moment.tm_min = 5;
    moment.tm_isdst = -1;
    time_t when = mktime(&moment);
    Settings settings;
    settings.author = "Tester";
    check(run, settings_format_date(settings, when) == "12-8-2026", "date: M-D-YYYY");
    settings.date_format = "YYYY-MM-DD";
    check(run, settings_format_date(settings, when) == "2026-12-08", "date: YYYY-MM-DD");
    check(run,
          stamp_fill_text("{date} {time} {author}", settings, when) == "2026-12-08 09:05 Tester",
          "stamp text placeholders");

    // Settings through the INI file: a theme that was set comes back, a missing one stays.
    settings.theme = "daylight";
    settings.stamps_panel_collapsed = true;
    IniFile settings_file;
    settings_to_ini(settings, settings_file);
    IniFile settings_reread;
    ini_parse(ini_format(settings_file), settings_reread);
    Settings settings_back;
    settings_from_ini(settings_reread, settings_back);
    check(run,
          settings_back.theme == "daylight" && settings_back.stamps_panel_collapsed &&
              settings_back.author == "Tester" && settings_back.date_format == "YYYY-MM-DD",
          "settings: round trip with the theme and the panel");
    IniFile old_file;
    ini_parse("[settings]\nauthor = A\n", old_file);
    Settings old_settings;
    settings_from_ini(old_file, old_settings);
    check(run,
          old_settings.theme == "matsuri" && !old_settings.stamps_panel_collapsed &&
              old_settings.author == "A",
          "settings: no theme in the file means the default");

    std::string pdf_date;
    check(run,
          pdf_date_from_time(when, pdf_date) && pdf_date.compare(0, 16, "D:20261208090500") == 0,
          "PDF date from a time");
    check(run, pdf_date_display("D:20261208090500-05'00'") == "2026-12-08 09:05:00",
          "PDF date for display");
}

// A text and an ink markup on a rotated page: written, read back, and drawn.
static void test_markup_write(TestRun& run)
{
    PdfDocument document;
    document.data = to_bytes(build_page_pdf("", 90, ""));
    check(run, pdf_document_load(document), "markup: page loads");

    FontFiles files;
    PdfFont font;
    check(run, markup_load_font(files, font), "markup: text font loads");

    std::vector<Stamp> defaults;
    stamps_default(defaults);
    Settings settings;
    settings.author = "Tester";
    time_t when = time(nullptr);
    Stamp dated;
    dated.name = "Date";
    Markup date_text;
    date_text.kind = MarkupKind::TEXT;
    date_text.text = "{date}";
    date_text.font_size = 8.0;
    dated.markups.push_back(date_text);
    std::vector<Markup> placed;
    stamp_place(dated, settings, when, 0, 50.0, 25.0, font, placed);
    Markup text = placed[0];
    stamp_place(defaults[0], settings, when, 0, 50.0, 70.0, font, placed);
    Markup ink = placed[0];

    std::vector<uint8_t> out;
    check(run, markup_write(document, { text, ink }, {}, when, out), "markup: writes");

    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written) && !written.repaired, "markup: result loads");
    const PdfObject* page = pdf_document_get(written, written.pages[0].number);
    const PdfObject* annotations = pdf_dictionary_get_resolved(written, *page, "Annots");
    check(run, annotations->type == PdfType::ARRAY && annotations->items.size() == 2,
          "markup: two annotations on the page");
    if (annotations->type != PdfType::ARRAY || annotations->items.size() != 2)
    {
        return;
    }

    const PdfObject* first = pdf_resolve(written, &annotations->items[0]);
    const PdfObject* second = pdf_resolve(written, &annotations->items[1]);
    const PdfObject* created = pdf_dictionary_get(*first, "CreationDate");
    const PdfObject* modified = pdf_dictionary_get(*first, "M");
    check(run,
          pdf_is_name(pdf_dictionary_get(*first, "Subtype"), "FreeText") &&
              pdf_is_name(pdf_dictionary_get(*second, "Subtype"), "Ink"),
          "markup: FreeText and Ink");
    check(run,
          pdf_dictionary_get(*first, "T") != nullptr &&
              pdf_dictionary_get(*first, "T")->text == "Tester",
          "markup: author");
    check(run, created != nullptr && modified != nullptr && created->text == modified->text,
          "markup: created and modified dates");
    check(run, pdf_dictionary_get(*first, "NM")->text != pdf_dictionary_get(*second, "NM")->text,
          "markup: unique names");

    // Drawn where they were placed (display points = pixels at 72 dpi).
    RenderCache cache;
    Bitmap bitmap;
    pdf_render_page(written, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, bitmap);
    check(run, count_ink(bitmap, 35, 18, 65, 32) > 10, "markup: text drawn at its place");
    check(run, count_ink(bitmap, 40, 60, 60, 80) > 10, "markup: ink drawn at its place");

    // Changes to existing markups: move the text 10 points right on screen, delete the ink.
    // The page is rotated 90, so "right on screen" is +y on the page.
    double old_rect[4] = {};
    const PdfObject* old_rect_object = pdf_dictionary_get(*first, "Rect");
    for (size_t i = 0; i < 4 && old_rect_object != nullptr; i++)
    {
        pdf_get_number(&old_rect_object->items[i], old_rect[i]);
    }
    MarkupChange move;
    move.number = annotations->items[0].reference_number;
    move.page_index = 0;
    move.move_x = 10.0;
    MarkupChange remove;
    remove.number = annotations->items[1].reference_number;
    remove.page_index = 0;
    remove.deleted = true;
    std::vector<uint8_t> changed_bytes;
    time_t later = when + 60;
    check(run, markup_write(written, {}, { move, remove }, later, changed_bytes),
          "markup change: writes");

    PdfDocument changed;
    changed.data = changed_bytes;
    check(run, pdf_document_load(changed), "markup change: result loads");
    const PdfObject* changed_page = pdf_document_get(changed, changed.pages[0].number);
    const PdfObject* left = pdf_dictionary_get_resolved(changed, *changed_page, "Annots");
    check(run, left->type == PdfType::ARRAY && left->items.size() == 1,
          "markup change: deleted markup removed from the page");
    if (left->type != PdfType::ARRAY || left->items.size() != 1)
    {
        return;
    }
    const PdfObject* moved = pdf_resolve(changed, &left->items[0]);
    const PdfObject* moved_rect = pdf_dictionary_get(*moved, "Rect");
    double new_y0 = 0.0;
    double new_x0 = 0.0;
    bool have_rect = moved_rect != nullptr && moved_rect->items.size() == 4 &&
                     pdf_get_number(&moved_rect->items[0], new_x0) &&
                     pdf_get_number(&moved_rect->items[1], new_y0);
    check(run,
          have_rect && std::fabs(new_x0 - old_rect[0]) < 0.001 &&
              std::fabs(new_y0 - old_rect[1] - 10.0) < 0.001,
          "markup change: moved through the page rotation");
    std::string later_date;
    pdf_date_from_time(later, later_date);
    check(run,
          pdf_dictionary_get(*moved, "M")->text == later_date &&
              pdf_dictionary_get(*moved, "CreationDate")->text != later_date,
          "markup change: modified date set, created date kept");
}

// Lines, reading markups back, stamps made from markups, and drawing them.
static void test_lines_and_stamps(TestRun& run)
{
    PdfDocument document;
    document.data = to_bytes(build_page_pdf("", 90, ""));
    check(run, pdf_document_load(document), "lines: page loads");
    FontFiles files;
    PdfFont font;
    markup_load_font(files, font);
    time_t when = time(nullptr);

    Markup line;
    line.kind = MarkupKind::LINE;
    line.subject = "Line";
    line.author = "Tester";
    line.created = when;
    line.modified = when;
    line.line_width = 2.0;
    line.color = { 1.0, 0.0, 0.0 };
    line.strokes.push_back({ { 10.0, 20.0 }, { 60.0, 20.0 } });
    markup_fit_strokes(line);
    check(run, std::fabs(line.x - 9.0) < 0.001 && std::fabs(line.width - 52.0) < 0.001,
          "lines: box from the strokes plus half the pen");

    Markup text;
    text.kind = MarkupKind::TEXT;
    text.text = "Checked";
    text.font_size = 10.0;
    text.color = { 0.0, 0.0, 1.0 };
    text.x = 20.0;
    text.y = 60.0;
    text.created = when;
    text.modified = when;
    markup_fit_text(text, font);

    std::vector<uint8_t> out;
    check(run, markup_write(document, { line, text }, {}, when, out), "lines: writes");
    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written), "lines: result loads");
    std::vector<PdfAnnotation> annotations;
    pdf_page_annotations(written, 0, annotations);
    check(run, annotations.size() == 2, "lines: two annotations");
    if (annotations.size() != 2)
    {
        return;
    }
    check(run,
          pdf_is_name(pdf_dictionary_get(*annotations[0].object, "Subtype"), "Line") &&
              pdf_dictionary_get(*annotations[0].object, "L") != nullptr,
          "lines: written as a Line annotation with /L");

    // Read back as markups: same places (display points), same content.
    Markup line_back;
    Markup text_back;
    check(run,
          markup_from_annotation(written, 0, *annotations[0].object, line_back) &&
              line_back.kind == MarkupKind::LINE && line_back.strokes.size() == 1 &&
              std::fabs(line_back.x - line.x) < 0.01 && std::fabs(line_back.y - line.y) < 0.01 &&
              std::fabs(line_back.line_width - 2.0) < 0.001,
          "read back: line");
    check(run,
          markup_from_annotation(written, 0, *annotations[1].object, text_back) &&
              text_back.kind == MarkupKind::TEXT && text_back.text == "Checked" &&
              std::fabs(text_back.font_size - 10.0) < 0.001 && text_back.color.b > 0.99 &&
              std::fabs(text_back.x - text.x) < 0.01,
          "read back: text, size and colour from /DA");

    // Bluebeam's text: black in /DA, the colour it is shown in in /DS.
    std::string bluebeam = "<< /Type /Annot /Subtype /FreeText /Rect [10 10 60 30] /Contents "
                           "(Node) /DA (0 0 0 rg /Helv 8 Tf) /DS (font: Helvetica 8pt; "
                           "background-color:#FFFFFF; color:#0255D6) >>";
    PdfLexer bluebeam_lexer;
    pdf_lexer_init(bluebeam_lexer, (const uint8_t*)bluebeam.data(), bluebeam.size(), 0);
    PdfObject bluebeam_text;
    Markup bluebeam_back;
    check(run,
          pdf_parse_object(bluebeam_lexer, bluebeam_text) &&
              markup_from_annotation(written, 0, bluebeam_text, bluebeam_back) &&
              std::fabs(bluebeam_back.color.r - 2.0 / 255.0) < 0.001 &&
              std::fabs(bluebeam_back.color.b - 214.0 / 255.0) < 0.001 &&
              std::fabs(bluebeam_back.font_size - 8.0) < 0.001,
          "read back: text colour from /DS over /DA");

    // A stamp from markups: positions relative to their corner, today's date as {date}.
    Settings settings;
    settings.author = "Tester";
    Markup dated = text;
    dated.text = "Done " + settings_format_date(settings, when);
    Stamp stamp;
    stamp_from_markups("Mine", { line, dated }, settings, when, stamp);
    check(run,
          stamp.markups.size() == 2 && stamp.markups[1].text == "Done {date}" &&
              std::fabs(stamp.markups[0].x) < 0.001,
          "stamp from markups: relative positions and {date}");

    std::vector<Markup> placed;
    stamp_place(stamp, settings, when, 0, 100.0, 100.0, font, placed);
    check(run,
          placed.size() == 2 && placed[1].subject == "Mine" && placed[1].author == "Tester" &&
              placed[1].text == dated.text,
          "stamp placed: date filled in, subject and author set");

    Bitmap bitmap;
    IntRect area;
    markup_draw(text, font, 2.0, bitmap, area);
    int drawn = 0;
    for (size_t i = 3; i < bitmap.pixels.size(); i += 4)
    {
        drawn += bitmap.pixels[i] > 0 ? 1 : 0;
    }
    check(run, bitmap.width > 0 && drawn > 20, "markup_draw: text drawn");
    Bitmap preview;
    stamp_draw(stamp, settings, font, 1.0, preview);
    check(run, preview.width > 40 && preview.height > 10, "stamp_draw: preview size");
}

// A signature from the pad: one ink markup at the stamp's corner, kept through the stamps file,
// and written as an Ink annotation when placed.
static void test_signature_stamp(TestRun& run)
{
    Stamp empty;
    check(run, !stamp_from_strokes("Empty", { {} }, Color{}, 1.5, empty),
          "signature: no points, no stamp");

    std::vector<std::vector<Point>> strokes = {
        { { 30.0, 40.0 }, { 80.0, 20.0 }, { 130.0, 45.0 } }, { { 140.0, 30.0 } }
    };
    Color blue = { 0.0, 0.0, 1.0 };
    Stamp stamp;
    check(run, stamp_from_strokes("Signature", strokes, blue, 2.0, stamp), "signature: made");
    if (stamp.markups.size() != 1)
    {
        check(run, false, "signature: one markup");
        return;
    }
    const Markup& ink = stamp.markups[0];
    check(run,
          ink.kind == MarkupKind::INK && ink.strokes.size() == 2 && ink.x == 0.0 && ink.y == 0.0 &&
              std::fabs(ink.width - 112.0) < 0.001 && std::fabs(ink.height - 27.0) < 0.001 &&
              std::fabs(ink.strokes[0][0].x - 1.0) < 0.001 && ink.color.b > 0.99,
          "signature: one ink markup at the corner, box around both strokes and the pen");

    // Saving under a name that exists replaces that stamp where it is; a new name goes last.
    std::vector<Stamp> list;
    stamps_default(list);
    Stamp other;
    other.name = "Other";
    stamps_put(list, other);
    size_t old_count = list.size();
    Stamp again_signature = stamp;
    again_signature.markups[0].line_width = 3.0;
    size_t first = stamps_put(list, stamp);
    size_t second = stamps_put(list, again_signature);
    check(run,
          first == old_count && second == first && list.size() == old_count + 1 &&
              list[first].markups[0].line_width == 3.0 && stamps_find(list, "Other") == 1 &&
              stamps_find(list, "Missing") == -1,
          "stamps: same name replaces in place, new name goes last");

    // A stamp's own author: kept in the stamps file, used when placing, kept when replaced.
    Stamp signed_stamp = stamp;
    signed_stamp.name = "Theirs";
    signed_stamp.author = "Other Person";
    std::vector<Stamp> signed_list = { signed_stamp };
    IniFile author_file;
    stamps_to_ini(signed_list, author_file);
    IniFile author_reread;
    ini_parse(ini_format(author_file), author_reread);
    std::vector<Stamp> author_back;
    stamps_from_ini(author_reread, author_back);
    Settings author_settings;
    author_settings.author = "Me";
    std::vector<Markup> by_them;
    std::vector<Markup> by_me;
    PdfFont no_font;
    stamp_place(author_back.empty() ? signed_stamp : author_back[0], author_settings, 0, 0, 50.0,
                50.0, no_font, by_them);
    stamp_place(stamp, author_settings, 0, 0, 50.0, 50.0, no_font, by_me);
    Stamp new_content = stamp;
    new_content.name = "Theirs";
    stamps_put(signed_list, new_content);
    check(run,
          author_back.size() == 1 && author_back[0].author == "Other Person" && !by_them.empty() &&
              by_them[0].author == "Other Person" && !by_me.empty() && by_me[0].author == "Me" &&
              signed_list[0].author == "Other Person",
          "stamps: a stamp's own author is saved, placed, and kept when replaced");

    IniFile written;
    stamps_to_ini({ stamp }, written);
    IniFile reread;
    ini_parse(ini_format(written), reread);
    std::vector<Stamp> again;
    check(run,
          stamps_from_ini(reread, again) && again.size() == 1 && again[0].name == "Signature" &&
              again[0].markups.size() == 1 && again[0].markups[0].strokes.size() == 2 &&
              again[0].markups[0].strokes[1].size() == 1 &&
              std::fabs(again[0].markups[0].line_width - 2.0) < 0.001,
          "signature: stamps file round trip");

    FontFiles files;
    PdfFont font;
    markup_load_font(files, font);
    Settings settings;
    settings.author = "Tester";
    time_t when = time(nullptr);
    std::vector<Markup> placed;
    stamp_place(stamp, settings, when, 0, 100.0, 100.0, font, placed);
    PdfDocument document;
    document.data = to_bytes(build_page_pdf("", 0, ""));
    check(run, pdf_document_load(document), "signature: page loads");
    std::vector<uint8_t> out;
    check(run, markup_write(document, placed, {}, when, out), "signature: placed and written");
    PdfDocument result;
    result.data = out;
    std::vector<PdfAnnotation> annotations;
    check(run, pdf_document_load(result), "signature: result loads");
    pdf_page_annotations(result, 0, annotations);
    check(run,
          annotations.size() == 1 &&
              pdf_is_name(pdf_dictionary_get(*annotations[0].object, "Subtype"), "Ink") &&
              pdf_dictionary_get(*annotations[0].object, "InkList") != nullptr,
          "signature: an Ink annotation with /InkList");
}

// Blank pages: inserted after a page inside a nested /Pages node (inheriting /Rotate) and after
// the last page, one with a markup on it; written as one update that keeps the original bytes.
static void test_insert_pages(TestRun& run)
{
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Kids [3 0 R 6 0 R] /Count 3 >>");
    pdf_add_object(pdf, 3,
                   "<< /Type /Pages /Parent 2 0 R /Kids [4 0 R 5 0 R] /Count 2 /Rotate 90 >>");
    pdf_add_object(pdf, 4, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 200 100] >>");
    pdf_add_object(pdf, 5, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 300 400] >>");
    pdf_add_object(pdf, 6, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>");
    finish_test_pdf(pdf);
    PdfDocument document;
    document.data = to_bytes(pdf.text);
    check(run, pdf_document_load(document) && document.pages.size() == 3,
          "insert pages: three pages load");
    if (document.pages.size() != 3)
    {
        return;
    }
    check(run,
          document.pages[0].ancestors.size() == 2 && document.pages[0].ancestors[1].number == 3 &&
              document.pages[2].ancestors.size() == 1 &&
              document.pages[2].ancestors[0].number == 2,
          "insert pages: pages know the nodes above them");

    check(run, pdf_pages_insert_blank(document, 3) == -1, "insert pages: no page 4 to follow");
    int first = pdf_pages_insert_blank(document, 0);
    int last = pdf_pages_insert_blank(document, 3);
    check(run,
          first == 1 && last == 4 && document.pages.size() == 5 &&
              pdf_pages_any_inserted(document) && document.pages[1].inserted &&
              document.pages[1].rotate == 90 && document.pages[1].media_box[2] == 200.0,
          "insert pages: in memory, after their page, with its size and rotation");

    Markup text;
    text.kind = MarkupKind::TEXT;
    text.text = "On the new page";
    text.page_index = 1;
    text.x = 10.0;
    text.y = 10.0;
    text.width = 60.0;
    text.height = 13.0;
    time_t when = time(nullptr);
    std::vector<uint8_t> out;
    check(run, markup_write(document, { text }, {}, when, out), "insert pages: written");
    check(run, document.pages[1].inserted && document.pages[1].number == 0,
          "insert pages: the open document keeps its in-memory pages");
    check(run,
          out.size() > document.data.size() &&
              std::equal(document.data.begin(), document.data.end(), out.begin()),
          "insert pages: the original bytes are kept");

    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written) && written.pages.size() == 5,
          "insert pages: five pages in the result");
    if (written.pages.size() != 5)
    {
        return;
    }
    const PdfPage* pages = written.pages.data();
    check(run,
          pages[0].number == 4 && pages[2].number == 5 && pages[3].number == 6 &&
              pages[1].rotate == 90 && pages[1].media_box[3] == 100.0 && pages[4].rotate == 0 &&
              pages[4].media_box[2] == 100.0,
          "insert pages: order, sizes and rotation");
    int64_t inner = 0;
    int64_t root = 0;
    pdf_get_int(pdf_dictionary_get(*pdf_document_get(written, 3), "Count"), inner);
    pdf_get_int(pdf_dictionary_get(*pdf_document_get(written, 2), "Count"), root);
    check(run, inner == 3 && root == 5, "insert pages: /Count raised up the tree");
    std::vector<PdfAnnotation> annotations;
    pdf_page_annotations(written, 1, annotations);
    const PdfObject* owner =
        annotations.size() == 1 ? pdf_dictionary_get(*annotations[0].object, "P") : nullptr;
    check(run,
          owner != nullptr && owner->type == PdfType::REFERENCE &&
              owner->reference_number == pages[1].number,
          "insert pages: a markup on the new page belongs to it");

    test_insert_pages_broken_tree(run);
}

// Export files: stamps with authors and a snapshot go out and come back whole; other INI
// files aren't taken for one; damaged snapshot data is dropped, not used.
// File > Open Recent: newest first, no repeats (case and slashes ignored), at most seven.
static void test_recent_files(TestRun& run)
{
    std::vector<std::string> files;
    for (int i = 1; i <= 9; i++)
    {
        recent_add(files, "C:\\docs\\file" + std::to_string(i) + ".pdf");
    }
    check(run, files.size() == MAX_RECENT_FILES, "recent: at most seven files");
    check(run, files.front() == "C:\\docs\\file9.pdf" && files.back() == "C:\\docs\\file3.pdf",
          "recent: newest first, oldest dropped");
    recent_add(files, "c:/DOCS/file5.PDF");
    check(run, files.size() == MAX_RECENT_FILES && files.front() == "c:/DOCS/file5.PDF",
          "recent: opening a listed file again moves it to the top");
    size_t count = 0;
    for (const std::string& file : files)
    {
        count += file.find("ile5") != std::string::npos || file.find("ILE5") != std::string::npos;
    }
    check(run, count == 1, "recent: no repeats");
    recent_remove(files, "C:\\docs\\file9.pdf");
    check(run, files.size() == MAX_RECENT_FILES - 1 && files[1] == "C:\\docs\\file8.pdf",
          "recent: a file removed");
}

static void test_stamps_export(TestRun& run)
{
    std::vector<Stamp> stamps;
    stamps_default(stamps);
    stamps[0].author = "Someone";
    Stamp snapshot;
    snapshot.name = "Logo";
    Markup copy;
    copy.kind = MarkupKind::SNAPSHOT;
    copy.width = 40.0;
    copy.height = 20.0;
    copy.snapshot_file = "snapshot-1.pdf";
    for (int i = 0; i < 300; i++)
    {
        copy.snapshot.push_back((uint8_t)(i * 7));
    }
    snapshot.markups.push_back(copy);
    stamps.push_back(snapshot);

    IniFile file;
    stamps_to_export_ini(stamps, file);
    IniFile reread;
    ini_parse(ini_format(file), reread);
    std::vector<Stamp> back;
    check(run,
          stamps_from_export_ini(reread, back) && back.size() == 2 &&
              back[0].author == "Someone" && back[1].markups.size() == 1 &&
              back[1].markups[0].snapshot == copy.snapshot &&
              back[1].markups[0].snapshot_file.empty(),
          "stamps export: authors and snapshot data come back, the snapshot without a file");

    IniFile plain;
    stamps_to_ini(stamps, plain);
    std::vector<Stamp> not_export;
    check(run, !stamps_from_export_ini(plain, not_export),
          "stamps export: a plain stamps file isn't taken for an export file");

    std::string damaged = ini_format(file);
    size_t data = damaged.find("data = ");
    if (data != std::string::npos)
    {
        damaged[data + 7] = 'Z';
    }
    IniFile damaged_file;
    ini_parse(damaged, damaged_file);
    std::vector<Stamp> damaged_back;
    check(run,
          data != std::string::npos && stamps_from_export_ini(damaged_file, damaged_back) &&
              damaged_back.size() == 2 && damaged_back[1].markups[0].snapshot.empty(),
          "stamps export: damaged snapshot data is dropped");

    check(run,
          stamps_unique_name(stamps, "Logo") == "Logo (2)" &&
              stamps_unique_name(stamps, "New") == "New",
          "stamps export: a taken name gets (2)");
}

// A damaged page tree: the root says the catalog is its parent, the inner node has no /Count
// and its /Parent points at a stray /Pages object, and a page has a /UserUnit. Counts must be
// right along the tree as read, the stray node and the catalog untouched.
static void test_insert_pages_broken_tree(TestRun& run)
{
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Parent 1 0 R /Kids [3 0 R] /Count 3 >>");
    pdf_add_object(pdf, 3, "<< /Type /Pages /Parent 7 0 R /Kids [4 0 R 5 0 R 6 0 R] >>");
    pdf_add_object(pdf, 4, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 200 100] /UserUnit 2 >>");
    pdf_add_object(pdf, 5, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 200 100] >>");
    pdf_add_object(pdf, 6, "<< /Type /Page /Parent 3 0 R /MediaBox [0 0 200 100] >>");
    pdf_add_object(pdf, 7, "<< /Type /Pages /Kids [] /Count 9 >>");
    finish_test_pdf(pdf);
    PdfDocument document;
    document.data = to_bytes(pdf.text);
    check(run, pdf_document_load(document) && document.pages.size() == 3,
          "broken tree: three pages load");
    if (document.pages.size() != 3)
    {
        return;
    }
    pdf_pages_insert_blank(document, 0);
    std::vector<uint8_t> out;
    check(run, markup_write(document, {}, {}, time(nullptr), out), "broken tree: written");

    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written) && written.pages.size() == 4,
          "broken tree: four pages in the result");
    int64_t root = 0;
    int64_t inner = 0;
    int64_t stray = 0;
    pdf_get_int(pdf_dictionary_get(*pdf_document_get(written, 2), "Count"), root);
    pdf_get_int(pdf_dictionary_get(*pdf_document_get(written, 3), "Count"), inner);
    pdf_get_int(pdf_dictionary_get(*pdf_document_get(written, 7), "Count"), stray);
    check(run, root == 4 && inner == 4 && stray == 9,
          "broken tree: counts along the tree as read, the stray node untouched");
    check(run, pdf_dictionary_get(*pdf_document_get(written, 1), "Count") == nullptr,
          "broken tree: the catalog gets no /Count");
    check(run, written.pages.size() == 4 && written.pages[1].user_unit == 2.0,
          "broken tree: the new page keeps its neighbour's /UserUnit");
}

// Pixels in the rectangle that aren't white.
static int count_ink(const Bitmap& bitmap, int x0, int y0, int x1, int y1)
{
    int count = 0;
    for (int y = y0; y < y1; y++)
    {
        for (int x = x0; x < x1; x++)
        {
            if (!pixel_is(bitmap, x, y, 255, 255, 255))
            {
                count++;
            }
        }
    }
    return count;
}

// Resizing: new markups scaled (text by font size, strokes by their points), and an existing
// markup scaled through the page's rotation when written.
static void test_markup_resize(TestRun& run)
{
    FontFiles files;
    PdfFont font;
    markup_load_font(files, font);
    time_t when = time(nullptr);

    Markup line;
    line.kind = MarkupKind::LINE;
    line.created = when;
    line.modified = when;
    line.line_width = 2.0;
    line.strokes.push_back({ { 10.0, 20.0 }, { 60.0, 20.0 } });
    markup_fit_strokes(line);
    Markup scaled_line = line;
    markup_scale(scaled_line, font, line.x, line.y, 2.0, 2.0);
    check(run,
          std::fabs(scaled_line.x - 9.0) < 0.001 && std::fabs(scaled_line.width - 104.0) < 0.001 &&
              scaled_line.line_width == 2.0,
          "resize: the box scales about the origin, pen width stays");

    Markup text;
    text.kind = MarkupKind::TEXT;
    text.text = "Checked";
    text.font_size = 10.0;
    text.x = 20.0;
    text.y = 60.0;
    markup_fit_text(text, font);
    Markup scaled_text = text;
    markup_scale(scaled_text, font, 20.0, 60.0, 2.0, 2.0);
    check(run,
          scaled_text.font_size == 20.0 &&
              std::fabs(scaled_text.width - 2.0 * text.width) < 0.001 && scaled_text.x == 20.0 &&
              scaled_text.y == 60.0,
          "resize: text scales by its font size");

    // Written on a page rotated 90: display x is page y. Scale the line 2x wide and 3x tall on
    // screen about its box corner.
    PdfDocument document;
    document.data = to_bytes(build_page_pdf("", 90, ""));
    check(run, pdf_document_load(document), "resize: page loads");
    std::vector<uint8_t> out;
    check(run, markup_write(document, { line, text }, {}, when, out), "resize: markups write");
    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written), "resize: written file loads");
    std::vector<PdfAnnotation> annotations;
    pdf_page_annotations(written, 0, annotations);
    if (annotations.size() != 2)
    {
        check(run, false, "resize: two annotations");
        return;
    }

    MarkupChange change;
    change.number = annotations[0].number;
    change.page_index = 0;
    change.box_x = line.x;
    change.box_y = line.y;
    change.scale_x = 2.0;
    change.scale_y = 3.0;
    MarkupChange text_change;
    text_change.number = annotations[1].number;
    text_change.page_index = 0;
    text_change.box_x = text.x;
    text_change.box_y = text.y;
    text_change.scale_x = 2.0;
    text_change.scale_y = 2.0;
    std::vector<uint8_t> changed_bytes;
    check(run, markup_write(written, {}, { change, text_change }, when + 60, changed_bytes),
          "resize: change writes");
    PdfDocument changed;
    changed.data = changed_bytes;
    check(run, pdf_document_load(changed), "resize: changed file loads");
    const PdfObject* resized = pdf_document_get(changed, change.number);
    double old_width = 0.0;
    double old_height = 0.0;
    double new_width = 0.0;
    double new_height = 0.0;
    bool have_rects =
        rect_size(pdf_dictionary_get(*pdf_document_get(written, change.number), "Rect"), old_width,
                  old_height) &&
        rect_size(pdf_dictionary_get(*resized, "Rect"), new_width, new_height);
    check(run,
          have_rects && std::fabs(new_width - 3.0 * old_width) < 0.001 &&
              std::fabs(new_height - 2.0 * old_height) < 0.001,
          "resize: /Rect scaled through the page rotation");
    const PdfObject* ends = pdf_dictionary_get(*resized, "L");
    double y0 = 0.0;
    double y1 = 0.0;
    bool have_ends = ends != nullptr && ends->type == PdfType::ARRAY && ends->items.size() == 4 &&
                     pdf_get_number(&ends->items[1], y0) && pdf_get_number(&ends->items[3], y1);
    check(run, have_ends && std::fabs(std::fabs(y1 - y0) - 100.0) < 0.001,
          "resize: /L scaled with the box");
    std::string later_date;
    pdf_date_from_time(when + 60, later_date);
    check(run, pdf_dictionary_get(*resized, "M")->text == later_date, "resize: modified date set");
    const PdfObject* appearance =
        pdf_dictionary_get(*pdf_document_get(changed, text_change.number), "DA");
    check(run, appearance != nullptr && appearance->text.find("/Helv 20 Tf") != std::string::npos,
          "resize: text font size in /DA scaled");
}

// The width and height of a [x0 y0 x1 y1] rectangle with x0 <= x1 and y0 <= y1.
static bool rect_size(const PdfObject* rect, double& width, double& height)
{
    double values[4] = {};
    if (rect == nullptr || rect->type != PdfType::ARRAY || rect->items.size() != 4)
    {
        return false;
    }
    for (size_t i = 0; i < 4; i++)
    {
        if (!pdf_get_number(&rect->items[i], values[i]))
        {
            return false;
        }
    }
    width = values[2] - values[0];
    height = values[3] - values[1];
    return width >= 0.0 && height >= 0.0;
}

// A snapshot of a black square on one page, placed on a rotated page: a new snapshot PDF, then
// a stamp annotation whose appearance draws the copied content where it was placed.
static void test_snapshots(TestRun& run)
{
    // The square covers page points 20-40 on both axes; on an unrotated 100x100 page that is
    // display x 20-40, y 60-80. The box takes it with a margin: display (10, 50) to (50, 90).
    PdfDocument source;
    source.data =
        to_bytes(build_page_pdf("0 0 0 rg 20 20 20 20 re f 0 0 0 rg 70 70 5 5 re f", 0, ""));
    check(run, pdf_document_load(source), "snapshot: source loads");
    std::vector<uint8_t> snapshot;
    check(run, snapshot_capture(source, 0, 10.0, 50.0, 40.0, 40.0, snapshot),
          "snapshot: captured");
    double width = 0.0;
    double height = 0.0;
    check(run, snapshot_size(snapshot, width, height) && width == 40.0 && height == 40.0,
          "snapshot: its page is the box");

    Bitmap drawn;
    check(run, snapshot_draw(snapshot, 40, 40, drawn), "snapshot: draws");
    check(run, count_ink(drawn, 12, 12, 28, 28) > 200 && count_ink(drawn, 0, 0, 8, 8) == 0,
          "snapshot: the square inside the box, white around it, the outside left out");

    // Placed on a page rotated 90, box at display (30, 30), 40x40: the square appears at
    // display (40-60, 40-60).
    PdfDocument target;
    target.data = to_bytes(build_page_pdf("", 90, ""));
    check(run, pdf_document_load(target), "snapshot: target loads");
    Markup markup;
    markup.kind = MarkupKind::SNAPSHOT;
    markup.snapshot = snapshot;
    markup.x = 30.0;
    markup.y = 30.0;
    markup.width = 40.0;
    markup.height = 40.0;
    markup.created = time(nullptr);
    markup.modified = markup.created;
    std::vector<uint8_t> out;
    check(run, markup_write(target, { markup }, {}, markup.created, out), "snapshot: placed");
    check(run,
          out.size() > target.data.size() &&
              std::equal(target.data.begin(), target.data.end(), out.begin()),
          "snapshot: original bytes kept");

    PdfDocument written;
    written.data = out;
    check(run, pdf_document_load(written), "snapshot: result loads");
    std::vector<PdfAnnotation> annotations;
    pdf_page_annotations(written, 0, annotations);
    bool one = annotations.size() == 1;
    check(run,
          one && pdf_is_name(pdf_dictionary_get(*annotations[0].object, "Subtype"), "Stamp") &&
              pdf_is_name(pdf_dictionary_get(*annotations[0].object, "IT"), "StampSnapshot"),
          "snapshot: a Stamp annotation with intent StampSnapshot");

    RenderCache cache;
    Bitmap page;
    pdf_render_page(written, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, page);
    check(run, count_ink(page, 42, 42, 58, 58) > 200, "snapshot: drawn where it was placed");
    check(run, count_ink(page, 31, 31, 38, 38) == 0 && count_ink(page, 0, 0, 25, 25) == 0,
          "snapshot: white around the copied square, nothing outside the box");
}

// Images: the JPEG decoder on its own, then images on a page: an RGB image with a soft mask,
// an image mask in the fill colour, an inline image, and the JPEG through DCTDecode.
static void test_images(TestRun& run)
{
    JpegImage jpeg;
    check(run,
          jpeg_decode(QUADRANT_JPEG, sizeof(QUADRANT_JPEG), jpeg) && jpeg.width == 16 &&
              jpeg.height == 16 && jpeg.components == 3,
          "jpeg: decodes a 4:2:0 baseline file");
    check(run,
          jpeg.samples.size() == 16 * 16 * 3 && sample_near(jpeg, 3, 3, 255, 0, 0) &&
              sample_near(jpeg, 12, 3, 0, 255, 0) && sample_near(jpeg, 3, 12, 0, 0, 255) &&
              sample_near(jpeg, 12, 12, 255, 255, 255),
          "jpeg: quadrant colours");
    JpegImage broken;
    check(run, !jpeg_decode(QUADRANT_JPEG, 20, broken), "jpeg: a cut-off file is refused");
    JpegImage progressive;
    check(run,
          jpeg_decode(QUADRANT_PROGRESSIVE_JPEG, sizeof(QUADRANT_PROGRESSIVE_JPEG), progressive) &&
              progressive.width == 16 && sample_near(progressive, 3, 3, 255, 0, 0) &&
              sample_near(progressive, 12, 3, 0, 255, 0) &&
              sample_near(progressive, 3, 12, 0, 0, 255) &&
              sample_near(progressive, 12, 12, 255, 255, 255),
          "jpeg: progressive file");

    // A 100x100 page (72 dpi: one pixel per point, y down from the top).
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf_add_object(pdf, 3,
                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
                   "/Resources << /XObject << /Im1 5 0 R /Im2 7 0 R /Jpg 8 0 R >> >> >>");
    // Grey behind the masked image; the image mask in red; an inline blue pixel; the JPEG.
    std::string content = "0.5 g 0 80 20 20 re f q 20 0 0 20 0 80 cm /Im1 Do Q "
                          "q 1 0 0 rg 40 0 0 10 30 80 cm /Im2 Do Q "
                          "q 10 0 0 10 80 80 cm BI /W 1 /H 1 /CS /RGB /BPC 8 ID ";
    content += std::string("\x00\x00\xFF", 3);
    content += " EI Q q 16 0 0 16 0 40 cm /Jpg Do Q";
    pdf_add_stream(pdf, 4, "", to_bytes(content));
    // 2x2 RGB: red, green / blue, white; its soft mask hides the white one.
    const uint8_t rgb[] = { 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255 };
    const uint8_t soft[] = { 255, 255, 255, 0 };
    pdf_add_stream(pdf, 5,
                   "/Type /XObject /Subtype /Image /Width 2 /Height 2 /ColorSpace /DeviceRGB "
                   "/BitsPerComponent 8 /SMask 6 0 R",
                   std::vector<uint8_t>(rgb, rgb + sizeof(rgb)));
    pdf_add_stream(pdf, 6,
                   "/Type /XObject /Subtype /Image /Width 2 /Height 2 /ColorSpace /DeviceGray "
                   "/BitsPerComponent 8",
                   std::vector<uint8_t>(soft, soft + sizeof(soft)));
    // 8x1 image mask: samples 0 (painted) on the left half.
    pdf_add_stream(pdf, 7,
                   "/Type /XObject /Subtype /Image /Width 8 /Height 1 /ImageMask true "
                   "/BitsPerComponent 1",
                   std::vector<uint8_t>{ 0x0F });
    pdf_add_stream(pdf, 8,
                   "/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB "
                   "/BitsPerComponent 8 /Filter /DCTDecode",
                   std::vector<uint8_t>(QUADRANT_JPEG, QUADRANT_JPEG + sizeof(QUADRANT_JPEG)));
    finish_test_pdf(pdf);

    PdfDocument document;
    document.data = to_bytes(pdf.text);
    check(run, pdf_document_load(document), "images: page loads");
    RenderCache cache;
    Bitmap page;
    pdf_render_page(document, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, true, page);
    check(run,
          pixel_near(page, 5, 5, 255, 0, 0) && pixel_near(page, 15, 5, 0, 255, 0) &&
              pixel_near(page, 5, 15, 0, 0, 255),
          "images: RGB samples, row 0 at the top");
    check(run, pixel_near(page, 15, 15, 128, 128, 128),
          "images: the soft mask lets the grey behind show through");
    check(run, pixel_near(page, 35, 15, 255, 0, 0) && pixel_near(page, 65, 15, 255, 255, 255),
          "images: an image mask paints the fill colour where its samples are 0");
    check(run, pixel_near(page, 85, 15, 0, 0, 255), "images: inline image");
    check(run, pixel_near(page, 3, 47, 255, 0, 0) && pixel_near(page, 12, 56, 255, 255, 255),
          "images: DCTDecode image");

    // An image claiming 2^32 x 2^32 pixels: refused before any size arithmetic can wrap.
    TestPdf image_pdf;
    pdf_begin(image_pdf);
    pdf_add_object(image_pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(image_pdf, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf_add_object(image_pdf, 3,
                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
                   "/Resources << /XObject << /Big 5 0 R >> >> >>");
    pdf_add_stream(image_pdf, 4, "", to_bytes("q 50 0 0 50 0 0 cm /Big Do Q"));
    pdf_add_stream(image_pdf, 5,
                   "/Type /XObject /Subtype /Image /Width 4294967296 /Height 4294967296 "
                   "/ColorSpace /DeviceGray /BitsPerComponent 8",
                   std::vector<uint8_t>(16, 0));
    finish_test_pdf(image_pdf);
    PdfDocument giant;
    giant.data = to_bytes(image_pdf.text);
    bool loaded = pdf_document_load(giant);
    RenderCache giant_cache;
    Bitmap giant_page;
    if (loaded)
    {
        pdf_render_page(giant, giant_cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, false, giant_page);
    }
    check(run, loaded && pixel_near(giant_page, 10, 90, 255, 255, 255),
          "images: absurd dimensions are refused, nothing drawn");
}

// Fonts drawn with a Windows substitute find their characters through /ToUnicode: a simple
// font whose codes mean nothing in WinAnsi (code 1 is "H"), and a composite font with no
// TrueType outlines (code 0x0102 is "H").
static void test_substitute_fonts(TestRun& run)
{
    std::string to_unicode = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
                             "1 begincodespacerange <00> <FF> endcodespacerange\n"
                             "1 beginbfchar <01> <0048> endbfchar\n"
                             "endcmap CMapName currentdict /CMap defineresource pop end end";
    std::string composite_map = "1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
                                "1 beginbfrange <0102> <0102> <0048> endbfrange";
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf_add_object(pdf, 3,
                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
                   "/Resources << /Font << /F1 5 0 R /F2 7 0 R >> >> >>");
    pdf_add_stream(
        pdf, 4, "",
        to_bytes("BT /F1 40 Tf 10 60 Td <01> Tj ET BT /F2 40 Tf 10 10 Td <0102> Tj ET"));
    pdf_add_object(pdf, 5,
                   "<< /Type /Font /Subtype /Type1 /BaseFont /SomeFont /ToUnicode 6 0 R "
                   "/FirstChar 1 /LastChar 1 /Widths [600] >>");
    pdf_add_stream(pdf, 6, "", to_bytes(to_unicode));
    pdf_add_object(pdf, 7,
                   "<< /Type /Font /Subtype /Type0 /BaseFont /OtherFont /Encoding /Identity-H "
                   "/DescendantFonts [8 0 R] /ToUnicode 9 0 R >>");
    pdf_add_object(pdf, 8,
                   "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /OtherFont "
                   "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> "
                   "/DW 600 >>");
    pdf_add_stream(pdf, 9, "", to_bytes(composite_map));
    finish_test_pdf(pdf);

    PdfDocument document;
    document.data = to_bytes(pdf.text);
    check(run, pdf_document_load(document), "substitute fonts: page loads");
    RenderCache cache;
    Bitmap page;
    pdf_render_page(document, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, false, page);
    check(run, count_ink(page, 10, 10, 45, 40) > 40,
          "substitute fonts: simple font's code found through /ToUnicode");
    check(run, count_ink(page, 10, 60, 45, 90) > 40,
          "substitute fonts: composite font without TrueType drawn through /ToUnicode");
}

// Files made to break things (found by fuzzing): each must load, render and stamp without
// crashing or hanging.
static void test_hostile_files(TestRun& run)
{
    // A trailer /Size near INT_MAX: new objects are numbered from the real object count, so
    // the stamped file reads back.
    std::string sized = build_page_pdf("", 0, "");
    size_t size_at = sized.find("/Size ");
    size_t size_end = sized.find(' ', size_at + 6);
    sized.replace(size_at, size_end - size_at, "/Size 2147483647");
    PdfDocument big_size;
    big_size.data = to_bytes(sized);
    check(run, pdf_document_load(big_size), "hostile: huge /Size loads");
    Markup text;
    text.kind = MarkupKind::TEXT;
    text.text = "x";
    text.width = 10.0;
    text.height = 10.0;
    std::vector<uint8_t> stamped;
    PdfDocument reread;
    bool wrote = markup_write(big_size, { text }, {}, time(nullptr), stamped);
    reread.data = stamped;
    std::vector<PdfAnnotation> annotations;
    if (wrote && pdf_document_load(reread))
    {
        pdf_page_annotations(reread, 0, annotations);
    }
    check(run, wrote && annotations.size() == 1, "hostile: huge /Size stamps and reads back");

    // A chain of 3000 dictionaries, each pointing at the next, copied by a snapshot: no stack
    // overflow.
    TestPdf chain;
    pdf_begin(chain);
    pdf_add_object(chain, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(chain, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf_add_object(chain, 3,
                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
                   "/Resources << /Next 5 0 R >> >>");
    pdf_add_stream(chain, 4, "", to_bytes("0 g 10 10 20 20 re f"));
    const int links = 3000;
    for (int number = 5; number < 5 + links; number++)
    {
        char body[64];
        snprintf(body, sizeof(body), "<< /Next %d 0 R >>", number + 1);
        pdf_add_object(chain, number, body);
    }
    pdf_add_object(chain, 5 + links, "<< >>");
    finish_test_pdf(chain);
    PdfDocument chained;
    chained.data = to_bytes(chain.text);
    std::vector<uint8_t> snapshot;
    check(run,
          pdf_document_load(chained) &&
              snapshot_capture(chained, 0, 0.0, 0.0, 50.0, 50.0, snapshot),
          "hostile: a long reference chain is copied without recursion");

    // A CID font whose /W range overflows when its length is computed: loads at once.
    TestPdf cid;
    pdf_begin(cid);
    pdf_add_object(cid, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(cid, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdf_add_object(cid, 3,
                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
                   "/Resources << /Font << /F1 5 0 R >> >> >>");
    pdf_add_stream(cid, 4, "", to_bytes("BT /F1 12 Tf 10 10 Td <0001> Tj ET"));
    pdf_add_object(cid, 5,
                   "<< /Type /Font /Subtype /Type0 /BaseFont /X /Encoding /Identity-H "
                   "/DescendantFonts [6 0 R] >>");
    pdf_add_object(cid, 6,
                   "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /X "
                   "/W [-9223372036854775807 9223372036854775807 500] >>");
    finish_test_pdf(cid);
    PdfDocument cid_document;
    cid_document.data = to_bytes(cid.text);
    RenderCache cache;
    Bitmap page;
    clock_t start = clock();
    bool loaded = pdf_document_load(cid_document);
    if (loaded)
    {
        pdf_render_page(cid_document, cache, 0, 72.0, IntRect{ 0, 0, 100, 100 }, false, page);
    }
    double seconds = (double)(clock() - start) / CLOCKS_PER_SEC;
    check(run, loaded && seconds < 30.0, "hostile: an overflowing /W range doesn't hang");
}

static bool sample_near(const JpegImage& image, int x, int y, int r, int g, int b)
{
    const uint8_t* p = &image.samples[((size_t)y * (size_t)image.width + (size_t)x) * 3];
    return std::abs(p[0] - r) < 24 && std::abs(p[1] - g) < 24 && std::abs(p[2] - b) < 24;
}

static bool pixel_near(const Bitmap& bitmap, int x, int y, int r, int g, int b)
{
    const uint8_t* p = &bitmap.pixels[((size_t)y * (size_t)bitmap.width + (size_t)x) * 4];
    return std::abs(p[0] - r) < 30 && std::abs(p[1] - g) < 30 && std::abs(p[2] - b) < 30;
}

// Appends a new object and changes the page, then reopens the result.
static void test_update(TestRun& run, const std::string& pdf, bool expect_xref_stream,
                        const char* name)
{
    char what[128];
    PdfDocument document;
    document.data = to_bytes(pdf);
    if (!pdf_document_load(document) || document.pages.empty())
    {
        snprintf(what, sizeof(what), "%s: original loads", name);
        check(run, false, what);
        return;
    }

    PdfUpdate update;
    pdf_update_init(document, update);

    PdfObject note = pdf_make_dictionary();
    pdf_dictionary_set(note, "Type", pdf_make_name("Annot"));
    pdf_dictionary_set(note, "T", pdf_make_string("tester"));
    int note_number = pdf_update_add(update, note);

    PdfObject page = *pdf_document_get(document, document.pages[0].number);
    PdfObject annotations = pdf_make_array();
    annotations.items.push_back(pdf_make_reference(note_number, 0));
    pdf_dictionary_set(page, "Annots", annotations);
    pdf_update_replace(update, document.pages[0].number, document.pages[0].generation, page);

    std::vector<uint8_t> out;
    snprintf(what, sizeof(what), "%s: writes", name);
    check(run, pdf_update_write(document, update, out), what);

    snprintf(what, sizeof(what), "%s: original bytes unchanged", name);
    check(run,
          out.size() > document.data.size() &&
              memcmp(out.data(), document.data.data(), document.data.size()) == 0,
          what);

    PdfDocument updated;
    updated.data = out;
    snprintf(what, sizeof(what), "%s: result loads", name);
    check(run, pdf_document_load(updated) && !updated.repaired, what);

    snprintf(what, sizeof(what), "%s: same kind of xref", name);
    check(run, updated.last_xref_is_stream == expect_xref_stream, what);

    if (updated.pages.empty())
    {
        return;
    }
    const PdfObject* new_page = pdf_document_get(updated, updated.pages[0].number);
    const PdfObject* new_annotations = pdf_dictionary_get_resolved(updated, *new_page, "Annots");
    const PdfObject* new_note =
        new_annotations->type == PdfType::ARRAY && !new_annotations->items.empty()
            ? pdf_resolve(updated, &new_annotations->items[0])
            : nullptr;
    snprintf(what, sizeof(what), "%s: new annotation reachable from the page", name);
    check(run,
          new_note != nullptr && new_note->type == PdfType::DICTIONARY &&
              pdf_dictionary_get(*new_note, "T") != nullptr &&
              pdf_dictionary_get(*new_note, "T")->text == "tester",
          what);

    snprintf(what, sizeof(what), "%s: old objects still readable", name);
    check(run, pdf_is_name(pdf_dictionary_get(*pdf_document_get(updated, 1), "Type"), "Catalog"),
          what);
}

// Catalog, page tree with an inherited MediaBox, one rotated page, a content stream.
static std::string build_classic_pdf()
{
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 200 100] >>");
    pdf_add_object(pdf, 3,
                   "<< /Type /Page /Parent 2 0 R /Rotate 90 /Contents 4 0 R /Resources << >> >>");
    pdf_add_stream(pdf, 4, "", to_bytes("0 0 m 10 10 l S"));

    size_t xref_offset = pdf.text.size();
    char line[64];
    snprintf(line, sizeof(line), "xref\n0 %zu\n", pdf.offsets.size());
    pdf.text += line;
    pdf.text += "0000000000 65535 f\r\n";
    for (size_t number = 1; number < pdf.offsets.size(); number++)
    {
        snprintf(line, sizeof(line), "%010zu 00000 n\r\n", pdf.offsets[number]);
        pdf.text += line;
    }
    snprintf(line, sizeof(line), "trailer\n<< /Size %zu /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n",
             pdf.offsets.size(), xref_offset);
    pdf.text += line;
    return pdf.text;
}

// Objects 1-3 compressed in object stream 5, content stream 4, xref stream 6 with a PNG
// predictor, like files from newer PDF writers.
static std::string build_xref_stream_pdf(bool hybrid)
{
    const char* bodies[] = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 200 100] >>",
        "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Resources << >> >>",
    };
    std::string header;
    std::string objects;
    char pair[32];
    for (int i = 0; i < 3; i++)
    {
        snprintf(pair, sizeof(pair), "%d %zu ", i + 1, objects.size());
        header += pair;
        objects += bodies[i];
        objects += "\n";
    }
    std::string object_stream = header + objects;
    std::vector<uint8_t> compressed;
    deflate_zlib((const uint8_t*)object_stream.data(), object_stream.size(), compressed);

    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_stream(pdf, 4, "", to_bytes("0 0 m 10 10 l S"));
    char dictionary[128];
    snprintf(dictionary, sizeof(dictionary), "/Type /ObjStm /N 3 /First %zu /Filter /FlateDecode",
             header.size());
    pdf_add_stream(pdf, 5, dictionary, compressed);

    // Xref rows: type (1 byte), offset or stream number (4), generation or index (2).
    size_t xref_offset = pdf.text.size();
    std::vector<uint8_t> rows;
    constexpr int ROW_LEN = 7;
    struct Row
    {
        uint64_t type;
        uint64_t field2;
        uint64_t field3;
    };
    Row table[7] = {
        { 0, 0, 65535 },
        { 2, 5, 0 },
        { 2, 5, 1 },
        { 2, 5, 2 },
        { 1, pdf.offsets[4], 0 },
        { 1, pdf.offsets[5], 0 },
        { 1, xref_offset, 0 },
    };
    for (const Row& row : table)
    {
        put_big_endian(rows, row.type, 1);
        put_big_endian(rows, row.field2, 4);
        put_big_endian(rows, row.field3, 2);
    }

    // PNG Up predictor: each row is prefixed with filter type 2 and stored as the difference
    // from the row above.
    std::vector<uint8_t> predicted;
    std::vector<uint8_t> previous(ROW_LEN, 0);
    for (size_t start = 0; start < rows.size(); start += ROW_LEN)
    {
        predicted.push_back(2);
        for (int i = 0; i < ROW_LEN; i++)
        {
            predicted.push_back((uint8_t)(rows[start + (size_t)i] - previous[(size_t)i]));
            previous[(size_t)i] = rows[start + (size_t)i];
        }
    }
    deflate_zlib(predicted.data(), predicted.size(), compressed);

    pdf_add_stream(pdf, 6,
                   "/Type /XRef /Size 7 /W [1 4 2] /Root 1 0 R /Filter /FlateDecode "
                   "/DecodeParms << /Predictor 12 /Columns 7 >>",
                   compressed);

    if (hybrid)
    {
        // §7.5.8.4: a classic table for older readers, listing the compressed objects as free,
        // and /XRefStm pointing at the stream that holds their real entries.
        size_t table_offset = pdf.text.size();
        char line[128];
        pdf.text += "xref\n0 7\n0000000000 65535 f\r\n";
        for (int number = 1; number <= 3; number++)
        {
            pdf.text += "0000000000 00000 f\r\n";
        }
        for (int number = 4; number <= 6; number++)
        {
            snprintf(line, sizeof(line), "%010zu 00000 n\r\n", pdf.offsets[(size_t)number]);
            pdf.text += line;
        }
        snprintf(line, sizeof(line),
                 "trailer\n<< /Size 7 /Root 1 0 R /XRefStm %zu >>\nstartxref\n%zu\n%%%%EOF\n",
                 xref_offset, table_offset);
        pdf.text += line;
        return pdf.text;
    }

    char tail[64];
    snprintf(tail, sizeof(tail), "startxref\n%zu\n%%%%EOF\n", xref_offset);
    pdf.text += tail;
    return pdf.text;
}

// One page, 100 x 100 points, with the given content and rotation. If form_content isn't
// empty, the page also has a form XObject /Fm0 with that content and BBox [0 0 50 50].
static std::string build_page_pdf(const std::string& content, int rotate,
                                  const std::string& form_content)
{
    bool has_form = !form_content.empty();
    TestPdf pdf;
    pdf_begin(pdf);
    pdf_add_object(pdf, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_add_object(pdf, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    char page[200];
    snprintf(page, sizeof(page),
             "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Rotate %d /Contents 4 0 R "
             "/Resources << %s >> >>",
             rotate, has_form ? "/XObject << /Fm0 5 0 R >>" : "");
    pdf_add_object(pdf, 3, page);
    pdf_add_stream(pdf, 4, "", to_bytes(content));
    if (has_form)
    {
        pdf_add_stream(pdf, 5, "/Type /XObject /Subtype /Form /BBox [0 0 50 50]",
                       to_bytes(form_content));
    }

    finish_test_pdf(pdf);
    return pdf.text;
}

// The xref table and trailer for objects 1..n added in order, catalog 1.
static void finish_test_pdf(TestPdf& pdf)
{
    size_t count = pdf.offsets.size();
    size_t xref_offset = pdf.text.size();
    char line[96];
    snprintf(line, sizeof(line), "xref\n0 %zu\n0000000000 65535 f\r\n", count);
    pdf.text += line;
    for (size_t number = 1; number < count; number++)
    {
        snprintf(line, sizeof(line), "%010zu 00000 n\r\n", pdf.offsets[number]);
        pdf.text += line;
    }
    snprintf(line, sizeof(line), "trailer\n<< /Size %zu /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n",
             count, xref_offset);
    pdf.text += line;
}

// Exact match: the test shapes are aligned to whole pixels, so their insides have full
// coverage.
static bool pixel_is(const Bitmap& bitmap, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || y < 0 || x >= bitmap.width || y >= bitmap.height)
    {
        return false;
    }
    const uint8_t* pixel = &bitmap.pixels[((size_t)y * (size_t)bitmap.width + (size_t)x) * 4];
    return pixel[0] == r && pixel[1] == g && pixel[2] == b;
}

static void pdf_begin(TestPdf& pdf)
{
    // The second line of high bytes marks the file as binary, as writers usually do.
    pdf.text = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    pdf.offsets.assign(1, 0);
}

static void pdf_add_object(TestPdf& pdf, int number, const std::string& body)
{
    if (pdf.offsets.size() <= (size_t)number)
    {
        pdf.offsets.resize((size_t)number + 1, 0);
    }
    pdf.offsets[(size_t)number] = pdf.text.size();

    char header[32];
    snprintf(header, sizeof(header), "%d 0 obj\n", number);
    pdf.text += header;
    pdf.text += body;
    pdf.text += "\nendobj\n";
}

static void pdf_add_stream(TestPdf& pdf, int number, const std::string& dictionary,
                           const std::vector<uint8_t>& data)
{
    char length[32];
    snprintf(length, sizeof(length), "/Length %zu", data.size());
    std::string body = "<< " + dictionary + " " + length + " >>\nstream\n";
    body.append(data.begin(), data.end());
    body += "\nendstream";
    pdf_add_object(pdf, number, body);
}

static void put_big_endian(std::vector<uint8_t>& out, uint64_t value, int width)
{
    for (int b = width - 1; b >= 0; b--)
    {
        out.push_back((uint8_t)(value >> (8 * b)));
    }
}
