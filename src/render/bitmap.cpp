#include "render/bitmap.hpp"

#include "file.hpp"
#include "log.hpp"

constexpr size_t BMP_FILE_HEADER_SIZE = 14;
constexpr size_t BMP_INFO_HEADER_SIZE = 40;
constexpr uint16_t BMP_BITS_PER_PIXEL = 24;

static void put_u16(std::vector<uint8_t>& out, uint16_t value);
static void put_u32(std::vector<uint8_t>& out, uint32_t value);

void bitmap_create(Bitmap& bitmap, int width, int height, uint8_t r, uint8_t g, uint8_t b)
{
    bitmap.width = width;
    bitmap.height = height;
    bitmap.pixels.resize((size_t)width * (size_t)height * 4);
    for (size_t i = 0; i < bitmap.pixels.size(); i += 4)
    {
        bitmap.pixels[i] = r;
        bitmap.pixels[i + 1] = g;
        bitmap.pixels[i + 2] = b;
        bitmap.pixels[i + 3] = 255;
    }
}

void bitmap_create_transparent(Bitmap& bitmap, int width, int height)
{
    bitmap.width = width;
    bitmap.height = height;
    bitmap.pixels.assign((size_t)width * (size_t)height * 4, 0);
}

// BITMAPFILEHEADER + BITMAPINFOHEADER, then BGR rows bottom to top, each padded to 4 bytes.
bool bitmap_write_bmp(const Bitmap& bitmap, const std::string& path)
{
    size_t row_len = ((size_t)bitmap.width * 3 + 3) & ~(size_t)3;
    size_t data_len = row_len * (size_t)bitmap.height;
    size_t header_len = BMP_FILE_HEADER_SIZE + BMP_INFO_HEADER_SIZE;
    if (header_len + data_len > UINT32_MAX)
    {
        log_error("image too large for a BMP file: %d x %d", bitmap.width, bitmap.height);
        return false;
    }

    std::vector<uint8_t> out;
    out.reserve(header_len + data_len);
    out.push_back('B');
    out.push_back('M');
    put_u32(out, (uint32_t)(header_len + data_len));
    put_u32(out, 0);
    put_u32(out, (uint32_t)header_len);

    put_u32(out, (uint32_t)BMP_INFO_HEADER_SIZE);
    put_u32(out, (uint32_t)bitmap.width);
    put_u32(out, (uint32_t)bitmap.height);
    put_u16(out, 1);
    put_u16(out, BMP_BITS_PER_PIXEL);
    put_u32(out, 0); // no compression
    put_u32(out, (uint32_t)data_len);
    put_u32(out, 2835); // 72 dpi in pixels per metre
    put_u32(out, 2835);
    put_u32(out, 0);
    put_u32(out, 0);

    for (int y = bitmap.height - 1; y >= 0; y--)
    {
        const uint8_t* row = &bitmap.pixels[(size_t)y * (size_t)bitmap.width * 4];
        for (int x = 0; x < bitmap.width; x++)
        {
            out.push_back(row[x * 4 + 2]);
            out.push_back(row[x * 4 + 1]);
            out.push_back(row[x * 4]);
        }
        for (size_t pad = (size_t)bitmap.width * 3; pad < row_len; pad++)
        {
            out.push_back(0);
        }
    }

    return file_write_all(path, out);
}

static void put_u16(std::vector<uint8_t>& out, uint16_t value)
{
    out.push_back((uint8_t)value);
    out.push_back((uint8_t)(value >> 8));
}

static void put_u32(std::vector<uint8_t>& out, uint32_t value)
{
    out.push_back((uint8_t)value);
    out.push_back((uint8_t)(value >> 8));
    out.push_back((uint8_t)(value >> 16));
    out.push_back((uint8_t)(value >> 24));
}
