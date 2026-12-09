#include "render/pdf_render.hpp"

#include "log.hpp"
#include "pdf/pdf_lexer.hpp"
#include "pdf/pdf_parser.hpp"
#include "render/path.hpp"
#include "render/stroke.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

constexpr double POINTS_PER_INCH = 72.0;
constexpr double FLATTEN_TOLERANCE = 0.2; // device pixels
constexpr double MIN_LINE_PIXELS = 1.0;   // thinner strokes and rules are drawn 1 pixel wide
constexpr int MAX_FORM_DEPTH = 16;
constexpr size_t MAX_OPERANDS = 64;
constexpr int64_t ANNOTATION_HIDDEN = 2; // §12.5.3, Table 165
constexpr int64_t ANNOTATION_NO_VIEW = 32;
constexpr int TEXT_MODE_INVISIBLE = 3; // §9.3.6, Table 106
constexpr int TEXT_MODE_CLIP_ONLY = 7;
constexpr int MAX_COLOR_COMPONENTS = 32; // §8.6.6.5: DeviceN allows up to 32 colorants
constexpr int MAX_INDEXED_HIGH = 255;
constexpr int MAX_PAGE_PIXELS = 1 << 24; // per side
constexpr int64_t MAX_ANNOTATION_PIXELS = 64LL * 1024 * 1024;
constexpr int64_t MAX_IMAGE_PIXELS = 64LL * 1024 * 1024;
constexpr size_t MAX_CACHED_IMAGE_BYTES = 512ull * 1024 * 1024;
constexpr size_t MAX_INLINE_IMAGE_KEYS = 32;

// §8.9.7, Table 93-94: abbreviations in inline images, and what they stand for.
struct Abbreviation
{
    const char* short_name;
    const char* full_name;
};

constexpr Abbreviation INLINE_KEYS[] = {
    { "W", "Width" },       { "H", "Height" },     { "BPC", "BitsPerComponent" },
    { "CS", "ColorSpace" }, { "D", "Decode" },     { "DP", "DecodeParms" },
    { "F", "Filter" },      { "IM", "ImageMask" }, { "I", "Interpolate" },
    { "L", "Length" },
};
// Limits that stop crafted content from taking unbounded time or memory.
constexpr int MAX_FORMS_DRAWN = 100000;   // form XObjects drawn in one render (a form drawing
                                          // another ten times, sixteen deep, is 10^16 draws)
constexpr size_t MAX_SAVED_STATES = 1024; // q nesting; deeper q/Q pairs are ignored
constexpr size_t MAX_DASH_ENTRIES = 1024; // a longer dash array is ignored
constexpr size_t MAX_CONTENT_BYTES = (size_t)256 * 1024 * 1024; // a page's content streams

enum class ColorSpaceKind
{
    GRAY,
    RGB,
    CMYK,
    INDEXED,
    SEPARATION, // also DeviceN: drawn as a gray tint
    PATTERN,
};

struct ColorSpace
{
    ColorSpaceKind kind = ColorSpaceKind::GRAY;
    int components = 1;
    ColorSpaceKind base = ColorSpaceKind::GRAY; // INDEXED: the colour space of the table
    int base_components = 1;
    std::vector<uint8_t> lookup; // INDEXED: the colour table
    int high = 0;                // INDEXED: highest index
};

// §8.4: the parts of the graphics state we use.
struct GraphicsState
{
    Matrix ctm;
    ColorSpace fill_space;
    ColorSpace stroke_space;
    Color fill_color;
    Color stroke_color;
    double fill_alpha = 1.0;
    double stroke_alpha = 1.0;
    StrokeStyle stroke;
    IntRect clip_rect;
    int clip_mask = -1; // index into Renderer::masks, -1 for none

    // §9.3: text state.
    double char_spacing = 0.0;
    double word_spacing = 0.0;
    double horizontal_scale = 1.0;
    double leading = 0.0;
    double rise = 0.0;
    double font_size = 0.0;
    int text_mode = 0;
    PdfFont* font = nullptr;
};

// A clip mask, covering only the area it can let through.
struct ClipMask
{
    IntRect rect;
    std::vector<uint8_t> data;
};

struct Renderer
{
    PdfDocument* document = nullptr;
    RenderCache* cache = nullptr;
    Bitmap* bitmap = nullptr;
    GraphicsState state;
    std::vector<GraphicsState> stack;
    Path path;
    bool clip_pending = false;
    FillRule clip_rule = FillRule::NONZERO;
    Matrix text_matrix;
    Matrix line_matrix;
    std::vector<ClipMask> masks;
    size_t stack_floor = 0;                   // a form's content can't pop states below this
    std::vector<const PdfObject*> open_forms; // forms being drawn, to stop loops
    int forms_drawn = 0;
    bool warned_forms = false;
    size_t ignored_saves = 0; // q operators past MAX_SAVED_STATES, each undone by one Q
    bool warned_images = false;
    bool warned_shadings = false;
    bool warned_patterns = false;
};

enum class Operator
{
    UNKNOWN,
    SAVE,
    RESTORE,
    CONCAT,
    LINE_WIDTH,
    LINE_CAP,
    LINE_JOIN,
    MITER_LIMIT,
    DASH,
    EXTENDED_STATE,
    MOVE,
    LINE,
    CURVE,
    CURVE_V,
    CURVE_Y,
    CLOSE,
    RECTANGLE,
    STROKE,
    CLOSE_STROKE,
    FILL,
    FILL_EVEN_ODD,
    FILL_STROKE,
    FILL_STROKE_EVEN_ODD,
    CLOSE_FILL_STROKE,
    CLOSE_FILL_STROKE_EVEN_ODD,
    END_PATH,
    CLIP,
    CLIP_EVEN_ODD,
    BEGIN_TEXT,
    END_TEXT,
    CHAR_SPACING,
    WORD_SPACING,
    HORIZONTAL_SCALE,
    LEADING,
    FONT,
    TEXT_MODE,
    RISE,
    TEXT_MOVE,
    TEXT_MOVE_LEADING,
    TEXT_MATRIX,
    NEXT_LINE,
    SHOW,
    SHOW_ARRAY,
    NEXT_LINE_SHOW,
    NEXT_LINE_SHOW_SPACING,
    STROKE_SPACE,
    FILL_SPACE,
    STROKE_COLOR,
    FILL_COLOR,
    STROKE_GRAY,
    FILL_GRAY,
    STROKE_RGB,
    FILL_RGB,
    STROKE_CMYK,
    FILL_CMYK,
    SHADING,
    XOBJECT,
    BEGIN_INLINE_IMAGE,
};

struct OperatorName
{
    const char* text;
    Operator op;
};

// §A.2, Table A.1.
constexpr OperatorName OPERATORS[] = {
    { "q", Operator::SAVE },
    { "Q", Operator::RESTORE },
    { "cm", Operator::CONCAT },
    { "w", Operator::LINE_WIDTH },
    { "J", Operator::LINE_CAP },
    { "j", Operator::LINE_JOIN },
    { "M", Operator::MITER_LIMIT },
    { "d", Operator::DASH },
    { "gs", Operator::EXTENDED_STATE },
    { "m", Operator::MOVE },
    { "l", Operator::LINE },
    { "c", Operator::CURVE },
    { "v", Operator::CURVE_V },
    { "y", Operator::CURVE_Y },
    { "h", Operator::CLOSE },
    { "re", Operator::RECTANGLE },
    { "S", Operator::STROKE },
    { "s", Operator::CLOSE_STROKE },
    { "f", Operator::FILL },
    { "F", Operator::FILL },
    { "f*", Operator::FILL_EVEN_ODD },
    { "B", Operator::FILL_STROKE },
    { "B*", Operator::FILL_STROKE_EVEN_ODD },
    { "b", Operator::CLOSE_FILL_STROKE },
    { "b*", Operator::CLOSE_FILL_STROKE_EVEN_ODD },
    { "n", Operator::END_PATH },
    { "W", Operator::CLIP },
    { "W*", Operator::CLIP_EVEN_ODD },
    { "BT", Operator::BEGIN_TEXT },
    { "ET", Operator::END_TEXT },
    { "Tc", Operator::CHAR_SPACING },
    { "Tw", Operator::WORD_SPACING },
    { "Tz", Operator::HORIZONTAL_SCALE },
    { "TL", Operator::LEADING },
    { "Tf", Operator::FONT },
    { "Tr", Operator::TEXT_MODE },
    { "Ts", Operator::RISE },
    { "Td", Operator::TEXT_MOVE },
    { "TD", Operator::TEXT_MOVE_LEADING },
    { "Tm", Operator::TEXT_MATRIX },
    { "T*", Operator::NEXT_LINE },
    { "Tj", Operator::SHOW },
    { "TJ", Operator::SHOW_ARRAY },
    { "'", Operator::NEXT_LINE_SHOW },
    { "\"", Operator::NEXT_LINE_SHOW_SPACING },
    { "CS", Operator::STROKE_SPACE },
    { "cs", Operator::FILL_SPACE },
    { "SC", Operator::STROKE_COLOR },
    { "SCN", Operator::STROKE_COLOR },
    { "sc", Operator::FILL_COLOR },
    { "scn", Operator::FILL_COLOR },
    { "G", Operator::STROKE_GRAY },
    { "g", Operator::FILL_GRAY },
    { "RG", Operator::STROKE_RGB },
    { "rg", Operator::FILL_RGB },
    { "K", Operator::STROKE_CMYK },
    { "k", Operator::FILL_CMYK },
    { "sh", Operator::SHADING },
    { "Do", Operator::XOBJECT },
    { "BI", Operator::BEGIN_INLINE_IMAGE },
};

static void run_content(Renderer& renderer, const std::vector<uint8_t>& content,
                        const PdfObject& resources);
static void run_operator(Renderer& renderer, Operator op, std::vector<PdfObject>& operands,
                         const PdfObject& resources, PdfLexer& lexer);
static Operator find_operator(const std::string& text);
static double number_at(const std::vector<PdfObject>& operands, size_t index);
static bool have_numbers(const std::vector<PdfObject>& operands, size_t count);
static Clip current_clip(const Renderer& renderer);
static void paint_path(Renderer& renderer, bool fill, FillRule rule, bool stroke);
static void fill_polygons(Renderer& renderer, const std::vector<FlatPath>& polygons, FillRule rule,
                          Color color, double alpha);
static void stroke_device(Renderer& renderer, const Path& path, const Matrix& m, Color color,
                          double alpha);
static void apply_clip(Renderer& renderer);
static void set_dash(Renderer& renderer, const std::vector<PdfObject>& operands);
static void apply_extended_state(Renderer& renderer, const PdfObject& resources,
                                 const std::string& name);
static void set_font(Renderer& renderer, const PdfObject& resources, const std::string& name,
                     double size);
static void move_text(Renderer& renderer, double x, double y);
static void show_text(Renderer& renderer, const std::string& bytes);
static void show_text_array(Renderer& renderer, const PdfObject& array);
static void draw_glyph(Renderer& renderer, const Path& glyph);
static const PdfObject* find_resource(Renderer& renderer, const PdfObject& resources,
                                      const char* category, const std::string& name);
static void set_color_space(Renderer& renderer, const PdfObject& resources,
                            const std::string& name, bool fill);
static ColorSpace parse_color_space(Renderer& renderer, const PdfObject* object);
static void set_color(Renderer& renderer, const std::vector<PdfObject>& operands, bool fill);
static Color to_rgb(const ColorSpace& space, const double* values);
static void draw_xobject(Renderer& renderer, const PdfObject& resources, const std::string& name);
static void draw_form(Renderer& renderer, const PdfObject& form,
                      const PdfObject& parent_resources);
static void skip_inline_image(PdfLexer& lexer);
static bool read_inline_image(PdfLexer& lexer, PdfObject& image);
static void draw_image(Renderer& renderer, const PdfObject& resources, const PdfObject& image,
                       bool cacheable);
static bool decode_image(Renderer& renderer, const PdfObject& resources, const PdfObject& image,
                         RenderImage& out);
static bool read_mask(Renderer& renderer, const PdfObject& mask, bool stencil, int& width,
                      int& height, std::vector<uint8_t>& values);
static ColorSpace image_color_space(Renderer& renderer, const PdfObject& resources,
                                    const PdfObject* object);
static uint32_t read_sample(const uint8_t* row, int64_t index, int bits);
static void draw_annotations(Renderer& renderer, const PdfPage& page, const Matrix& page_matrix);
static void draw_annotation(Renderer& renderer, const PdfObject& annotation_object,
                            const Matrix& page_matrix);
static bool annotation_visible(PdfDocument& document, const PdfObject& annotation);
static bool read_rect(PdfDocument& document, const PdfObject* object, double rect[4]);
static void push_state(Renderer& renderer);
static void pop_state(Renderer& renderer);
static void free_unused_masks(Renderer& renderer);
static void read_contents(PdfDocument& document, const PdfObject& page_object,
                          std::vector<uint8_t>& content);

void pdf_render_page_size(const PdfPage& page, double dpi, int& width, int& height)
{
    double scale = dpi / POINTS_PER_INCH;
    double page_width = page.crop_box[2] - page.crop_box[0];
    double page_height = page.crop_box[3] - page.crop_box[1];
    if (page.rotate == 90 || page.rotate == 270)
    {
        double swap = page_width;
        page_width = page_height;
        page_height = swap;
    }
    // Clamped so a broken page box can't overflow an int.
    width = (int)std::clamp(std::ceil(page_width * scale - 0.01), 0.0, (double)MAX_PAGE_PIXELS);
    height = (int)std::clamp(std::ceil(page_height * scale - 0.01), 0.0, (double)MAX_PAGE_PIXELS);
}

// §8.3.2.3 and /Rotate (§7.7.3.3, clockwise): crop box corner to the pixel origin, y down.
Matrix pdf_render_page_matrix(const PdfPage& page, double dpi)
{
    double s = dpi / POINTS_PER_INCH;
    double x0 = page.crop_box[0];
    double y0 = page.crop_box[1];
    double x1 = page.crop_box[2];
    double y1 = page.crop_box[3];

    Matrix m;
    switch (page.rotate)
    {
        case 90:
            m = { 0.0, s, s, 0.0, -y0 * s, -x0 * s };
            break;
        case 180:
            m = { -s, 0.0, 0.0, s, x1 * s, -y0 * s };
            break;
        case 270:
            m = { 0.0, -s, -s, 0.0, y1 * s, x1 * s };
            break;
        default:
            m = { s, 0.0, 0.0, -s, -x0 * s, y1 * s };
            break;
    }
    return m;
}

void pdf_render_page(PdfDocument& document, RenderCache& cache, size_t page_index, double dpi,
                     const IntRect& area, bool annotations, Bitmap& bitmap)
{
    int width = area.x1 - area.x0;
    int height = area.y1 - area.y0;
    bitmap_create(bitmap, width > 0 ? width : 0, height > 0 ? height : 0, 255, 255, 255);
    if (width <= 0 || height <= 0 || page_index >= document.pages.size())
    {
        return;
    }

    const PdfPage& page = document.pages[page_index];
    Matrix page_matrix =
        matrix_multiply(pdf_render_page_matrix(page, dpi), matrix_translate(-area.x0, -area.y0));

    Renderer renderer;
    renderer.document = &document;
    renderer.cache = &cache;
    renderer.bitmap = &bitmap;
    renderer.state.ctm = page_matrix;
    renderer.state.clip_rect = IntRect{ 0, 0, width, height };

    const PdfObject* page_object = pdf_document_get(document, page.number);
    std::vector<uint8_t> content;
    read_contents(document, *page_object, content);
    run_content(renderer, content, page.resources);

    if (annotations)
    {
        draw_annotations(renderer, page, page_matrix);
    }
}

void pdf_page_annotations(PdfDocument& document, size_t page_index,
                          std::vector<PdfAnnotation>& out)
{
    out.clear();
    if (page_index >= document.pages.size())
    {
        return;
    }
    const PdfPage& page = document.pages[page_index];
    const PdfObject* page_object = pdf_document_get(document, page.number);
    const PdfObject* annotations = pdf_dictionary_get_resolved(document, *page_object, "Annots");
    if (annotations->type != PdfType::ARRAY)
    {
        return;
    }

    for (const PdfObject& item : annotations->items)
    {
        const PdfObject* annotation = pdf_resolve(document, &item);
        double rect[4];
        if (annotation->type != PdfType::DICTIONARY ||
            !annotation_visible(document, *annotation) ||
            !read_rect(document, pdf_dictionary_get(*annotation, "Rect"), rect))
        {
            continue;
        }

        PdfAnnotation entry;
        entry.object = annotation;
        if (item.type == PdfType::REFERENCE)
        {
            entry.number = item.reference_number;
            entry.generation = item.reference_generation;
        }
        entry.rect = { rect[0], rect[1], rect[2], rect[3] };
        out.push_back(entry);
    }
}

void pdf_render_annotation(PdfDocument& document, RenderCache& cache, size_t page_index,
                           const PdfObject& annotation, double dpi, Bitmap& bitmap, IntRect& area)
{
    bitmap_create_transparent(bitmap, 0, 0);
    area = IntRect{};
    double rect[4];
    if (page_index >= document.pages.size() ||
        !read_rect(document, pdf_dictionary_get(annotation, "Rect"), rect))
    {
        return;
    }

    // The annotation's pixels: its /Rect on the page, one pixel extra for anti-aliased edges.
    Matrix page_matrix = pdf_render_page_matrix(document.pages[page_index], dpi);
    Point corners[4] = {
        { rect[0], rect[1] }, { rect[2], rect[1] }, { rect[0], rect[3] }, { rect[2], rect[3] }
    };
    double min_x = 1e300;
    double min_y = 1e300;
    double max_x = -1e300;
    double max_y = -1e300;
    for (Point corner : corners)
    {
        Point p = matrix_apply(page_matrix, corner);
        min_x = std::fmin(min_x, p.x);
        min_y = std::fmin(min_y, p.y);
        max_x = std::fmax(max_x, p.x);
        max_y = std::fmax(max_y, p.y);
    }
    area = { (int)std::floor(min_x) - 1, (int)std::floor(min_y) - 1, (int)std::ceil(max_x) + 1,
             (int)std::ceil(max_y) + 1 };
    int width = area.x1 - area.x0;
    int height = area.y1 - area.y0;
    if (width <= 0 || height <= 0 || (int64_t)width * height > MAX_ANNOTATION_PIXELS)
    {
        area = IntRect{};
        return;
    }

    bitmap_create_transparent(bitmap, width, height);
    Matrix matrix = matrix_multiply(page_matrix, matrix_translate(-area.x0, -area.y0));
    Renderer renderer;
    renderer.document = &document;
    renderer.cache = &cache;
    renderer.bitmap = &bitmap;
    renderer.state.ctm = matrix;
    renderer.state.clip_rect = IntRect{ 0, 0, width, height };
    draw_annotation(renderer, annotation, matrix);
}

// §7.8.2: the page's content is one stream or an array of streams joined together.
static void read_contents(PdfDocument& document, const PdfObject& page_object,
                          std::vector<uint8_t>& content)
{
    const PdfObject* contents = pdf_dictionary_get_resolved(document, page_object, "Contents");
    std::vector<const PdfObject*> streams;
    if (contents->type == PdfType::STREAM)
    {
        streams.push_back(contents);
    }
    else if (contents->type == PdfType::ARRAY)
    {
        for (const PdfObject& item : contents->items)
        {
            streams.push_back(pdf_resolve(document, &item));
        }
    }

    for (const PdfObject* stream : streams)
    {
        std::vector<uint8_t> decoded;
        if (stream->type != PdfType::STREAM ||
            !pdf_document_decode_stream(document, *stream, decoded))
        {
            continue;
        }
        if (content.size() + decoded.size() >= MAX_CONTENT_BYTES)
        {
            log_warning("page content is over %zu bytes; ignoring the rest", MAX_CONTENT_BYTES);
            return;
        }
        content.insert(content.end(), decoded.begin(), decoded.end());
        content.push_back('\n');
    }
}

// §7.8.2: operands come before their operator.
static void run_content(Renderer& renderer, const std::vector<uint8_t>& content,
                        const PdfObject& resources)
{
    PdfLexer lexer;
    pdf_lexer_init(lexer, content.data(), content.size(), 0);
    std::vector<PdfObject> operands;

    while (true)
    {
        size_t start = lexer.position;
        PdfToken token;
        if (!pdf_lexer_next(lexer, token))
        {
            break;
        }

        bool is_operator = token.type == PdfTokenType::KEYWORD && token.text != "true" &&
                           token.text != "false" && token.text != "null";
        if (is_operator)
        {
            run_operator(renderer, find_operator(token.text), operands, resources, lexer);
            operands.clear();
            continue;
        }

        lexer.position = start;
        PdfObject operand;
        if (!pdf_parse_object(lexer, operand))
        {
            // Something that is neither operand nor operator (a stray "]"): skip it.
            lexer.position = start;
            pdf_lexer_next(lexer, token);
            continue;
        }
        if (operands.size() < MAX_OPERANDS)
        {
            operands.push_back(operand);
        }
    }
}

static Operator find_operator(const std::string& text)
{
    for (const OperatorName& entry : OPERATORS)
    {
        if (text == entry.text)
        {
            return entry.op;
        }
    }
    return Operator::UNKNOWN;
}

static void run_operator(Renderer& renderer, Operator op, std::vector<PdfObject>& operands,
                         const PdfObject& resources, PdfLexer& lexer)
{
    GraphicsState& state = renderer.state;
    switch (op)
    {
        case Operator::UNKNOWN:
            // Marked content (BDC, EMC, ...), compatibility sections and anything unknown.
            return;

        case Operator::SAVE:
            push_state(renderer);
            return;

        case Operator::RESTORE:
            pop_state(renderer);
            return;

        case Operator::CONCAT:
            if (have_numbers(operands, 6))
            {
                Matrix m = { number_at(operands, 0), number_at(operands, 1),
                             number_at(operands, 2), number_at(operands, 3),
                             number_at(operands, 4), number_at(operands, 5) };
                state.ctm = matrix_multiply(m, state.ctm);
            }
            return;

        case Operator::LINE_WIDTH:
            if (have_numbers(operands, 1))
            {
                state.stroke.width = number_at(operands, 0);
            }
            return;

        case Operator::LINE_CAP:
            if (have_numbers(operands, 1))
            {
                int cap = (int)number_at(operands, 0);
                state.stroke.cap =
                    cap == 1 ? LineCap::ROUND : (cap == 2 ? LineCap::SQUARE : LineCap::BUTT);
            }
            return;

        case Operator::LINE_JOIN:
            if (have_numbers(operands, 1))
            {
                int join = (int)number_at(operands, 0);
                state.stroke.join =
                    join == 1 ? LineJoin::ROUND : (join == 2 ? LineJoin::BEVEL : LineJoin::MITER);
            }
            return;

        case Operator::MITER_LIMIT:
            if (have_numbers(operands, 1))
            {
                state.stroke.miter_limit = number_at(operands, 0);
            }
            return;

        case Operator::DASH:
            set_dash(renderer, operands);
            return;

        case Operator::EXTENDED_STATE:
            if (!operands.empty() && operands[0].type == PdfType::NAME)
            {
                apply_extended_state(renderer, resources, operands[0].text);
            }
            return;

        case Operator::MOVE:
            if (have_numbers(operands, 2))
            {
                path_move_to(renderer.path, { number_at(operands, 0), number_at(operands, 1) });
            }
            return;

        case Operator::LINE:
            if (have_numbers(operands, 2))
            {
                path_line_to(renderer.path, { number_at(operands, 0), number_at(operands, 1) });
            }
            return;

        case Operator::CURVE:
            if (have_numbers(operands, 6))
            {
                path_cubic_to(renderer.path, { number_at(operands, 0), number_at(operands, 1) },
                              { number_at(operands, 2), number_at(operands, 3) },
                              { number_at(operands, 4), number_at(operands, 5) });
            }
            return;

        case Operator::CURVE_V:
            // §8.5.2.2: the first control point is the current point.
            if (have_numbers(operands, 4) && !renderer.path.points.empty())
            {
                Point current = renderer.path.points.back();
                path_cubic_to(renderer.path, current,
                              { number_at(operands, 0), number_at(operands, 1) },
                              { number_at(operands, 2), number_at(operands, 3) });
            }
            return;

        case Operator::CURVE_Y:
            // The second control point is the end point.
            if (have_numbers(operands, 4))
            {
                Point end = { number_at(operands, 2), number_at(operands, 3) };
                path_cubic_to(renderer.path, { number_at(operands, 0), number_at(operands, 1) },
                              end, end);
            }
            return;

        case Operator::CLOSE:
            path_close(renderer.path);
            return;

        case Operator::RECTANGLE:
            if (have_numbers(operands, 4))
            {
                path_rect(renderer.path, number_at(operands, 0), number_at(operands, 1),
                          number_at(operands, 2), number_at(operands, 3));
            }
            return;

        case Operator::STROKE:
            paint_path(renderer, false, FillRule::NONZERO, true);
            return;

        case Operator::CLOSE_STROKE:
            path_close(renderer.path);
            paint_path(renderer, false, FillRule::NONZERO, true);
            return;

        case Operator::FILL:
            paint_path(renderer, true, FillRule::NONZERO, false);
            return;

        case Operator::FILL_EVEN_ODD:
            paint_path(renderer, true, FillRule::EVEN_ODD, false);
            return;

        case Operator::FILL_STROKE:
            paint_path(renderer, true, FillRule::NONZERO, true);
            return;

        case Operator::FILL_STROKE_EVEN_ODD:
            paint_path(renderer, true, FillRule::EVEN_ODD, true);
            return;

        case Operator::CLOSE_FILL_STROKE:
            path_close(renderer.path);
            paint_path(renderer, true, FillRule::NONZERO, true);
            return;

        case Operator::CLOSE_FILL_STROKE_EVEN_ODD:
            path_close(renderer.path);
            paint_path(renderer, true, FillRule::EVEN_ODD, true);
            return;

        case Operator::END_PATH:
            paint_path(renderer, false, FillRule::NONZERO, false);
            return;

        case Operator::CLIP:
            renderer.clip_pending = true;
            renderer.clip_rule = FillRule::NONZERO;
            return;

        case Operator::CLIP_EVEN_ODD:
            renderer.clip_pending = true;
            renderer.clip_rule = FillRule::EVEN_ODD;
            return;

        case Operator::BEGIN_TEXT:
            renderer.text_matrix = Matrix{};
            renderer.line_matrix = Matrix{};
            return;

        case Operator::END_TEXT:
            return;

        case Operator::CHAR_SPACING:
            if (have_numbers(operands, 1))
            {
                state.char_spacing = number_at(operands, 0);
            }
            return;

        case Operator::WORD_SPACING:
            if (have_numbers(operands, 1))
            {
                state.word_spacing = number_at(operands, 0);
            }
            return;

        case Operator::HORIZONTAL_SCALE:
            if (have_numbers(operands, 1))
            {
                state.horizontal_scale = number_at(operands, 0) / 100.0;
            }
            return;

        case Operator::LEADING:
            if (have_numbers(operands, 1))
            {
                state.leading = number_at(operands, 0);
            }
            return;

        case Operator::FONT:
            if (operands.size() >= 2 && operands[0].type == PdfType::NAME &&
                (operands[1].type == PdfType::INT || operands[1].type == PdfType::REAL))
            {
                set_font(renderer, resources, operands[0].text, number_at(operands, 1));
            }
            return;

        case Operator::TEXT_MODE:
            if (have_numbers(operands, 1))
            {
                state.text_mode = (int)number_at(operands, 0);
            }
            return;

        case Operator::RISE:
            if (have_numbers(operands, 1))
            {
                state.rise = number_at(operands, 0);
            }
            return;

        case Operator::TEXT_MOVE:
            if (have_numbers(operands, 2))
            {
                move_text(renderer, number_at(operands, 0), number_at(operands, 1));
            }
            return;

        case Operator::TEXT_MOVE_LEADING:
            if (have_numbers(operands, 2))
            {
                state.leading = -number_at(operands, 1);
                move_text(renderer, number_at(operands, 0), number_at(operands, 1));
            }
            return;

        case Operator::TEXT_MATRIX:
            if (have_numbers(operands, 6))
            {
                renderer.text_matrix = { number_at(operands, 0), number_at(operands, 1),
                                         number_at(operands, 2), number_at(operands, 3),
                                         number_at(operands, 4), number_at(operands, 5) };
                renderer.line_matrix = renderer.text_matrix;
            }
            return;

        case Operator::NEXT_LINE:
            move_text(renderer, 0.0, -state.leading);
            return;

        case Operator::SHOW:
            if (!operands.empty() && operands[0].type == PdfType::STRING)
            {
                show_text(renderer, operands[0].text);
            }
            return;

        case Operator::SHOW_ARRAY:
            if (!operands.empty() && operands[0].type == PdfType::ARRAY)
            {
                show_text_array(renderer, operands[0]);
            }
            return;

        case Operator::NEXT_LINE_SHOW:
            move_text(renderer, 0.0, -state.leading);
            if (!operands.empty() && operands[0].type == PdfType::STRING)
            {
                show_text(renderer, operands[0].text);
            }
            return;

        case Operator::NEXT_LINE_SHOW_SPACING:
            if (operands.size() >= 3 && have_numbers(operands, 2) &&
                operands[2].type == PdfType::STRING)
            {
                state.word_spacing = number_at(operands, 0);
                state.char_spacing = number_at(operands, 1);
                move_text(renderer, 0.0, -state.leading);
                show_text(renderer, operands[2].text);
            }
            return;

        case Operator::STROKE_SPACE:
        case Operator::FILL_SPACE:
            if (!operands.empty() && operands[0].type == PdfType::NAME)
            {
                set_color_space(renderer, resources, operands[0].text, op == Operator::FILL_SPACE);
            }
            return;

        case Operator::STROKE_COLOR:
            set_color(renderer, operands, false);
            return;

        case Operator::FILL_COLOR:
            set_color(renderer, operands, true);
            return;

        case Operator::STROKE_GRAY:
        case Operator::FILL_GRAY:
        {
            bool fill = op == Operator::FILL_GRAY;
            ColorSpace& space = fill ? state.fill_space : state.stroke_space;
            space = ColorSpace{};
            set_color(renderer, operands, fill);
            return;
        }

        case Operator::STROKE_RGB:
        case Operator::FILL_RGB:
        {
            bool fill = op == Operator::FILL_RGB;
            ColorSpace& space = fill ? state.fill_space : state.stroke_space;
            space = ColorSpace{};
            space.kind = ColorSpaceKind::RGB;
            space.components = 3;
            set_color(renderer, operands, fill);
            return;
        }

        case Operator::STROKE_CMYK:
        case Operator::FILL_CMYK:
        {
            bool fill = op == Operator::FILL_CMYK;
            ColorSpace& space = fill ? state.fill_space : state.stroke_space;
            space = ColorSpace{};
            space.kind = ColorSpaceKind::CMYK;
            space.components = 4;
            set_color(renderer, operands, fill);
            return;
        }

        case Operator::SHADING:
            if (!renderer.warned_shadings)
            {
                log_warning("shadings (sh) aren't drawn yet");
                renderer.warned_shadings = true;
            }
            return;

        case Operator::XOBJECT:
            if (!operands.empty() && operands[0].type == PdfType::NAME)
            {
                draw_xobject(renderer, resources, operands[0].text);
            }
            return;

        case Operator::BEGIN_INLINE_IMAGE:
        {
            PdfObject image;
            if (read_inline_image(lexer, image))
            {
                draw_image(renderer, resources, image, false);
            }
            return;
        }
    }
}

static double number_at(const std::vector<PdfObject>& operands, size_t index)
{
    double value = 0.0;
    pdf_get_number(&operands[index], value);
    return value;
}

// True if there are at least count operands and the first count are numbers.
static bool have_numbers(const std::vector<PdfObject>& operands, size_t count)
{
    if (operands.size() < count)
    {
        return false;
    }
    for (size_t i = 0; i < count; i++)
    {
        PdfType type = operands[i].type;
        if (type != PdfType::INT && type != PdfType::REAL)
        {
            return false;
        }
    }
    return true;
}

static Clip current_clip(const Renderer& renderer)
{
    Clip clip;
    clip.rect = renderer.state.clip_rect;
    if (renderer.state.clip_mask >= 0)
    {
        const ClipMask& mask = renderer.masks[(size_t)renderer.state.clip_mask];
        clip.mask = mask.data.data();
        clip.mask_rect = mask.rect;
    }
    return clip;
}

// Fills and/or strokes the current path, then applies a pending clip and starts a new path
// (§8.5.3, §8.5.4).
static void paint_path(Renderer& renderer, bool fill, FillRule rule, bool stroke)
{
    GraphicsState& state = renderer.state;
    if (fill && !path_is_empty(renderer.path))
    {
        std::vector<FlatPath> polygons;
        double rect[4];
        if (path_as_rect(renderer.path, state.ctm, rect))
        {
            // Hairline rules drawn as thin filled rectangles stay visible: at least 1 pixel.
            for (int axis = 0; axis < 2; axis++)
            {
                double size = rect[axis + 2] - rect[axis];
                if (size < MIN_LINE_PIXELS)
                {
                    double middle = (rect[axis] + rect[axis + 2]) / 2.0;
                    rect[axis] = middle - MIN_LINE_PIXELS / 2.0;
                    rect[axis + 2] = middle + MIN_LINE_PIXELS / 2.0;
                }
            }
            FlatPath box;
            box.points = { { rect[0], rect[1] },
                           { rect[2], rect[1] },
                           { rect[2], rect[3] },
                           { rect[0], rect[3] } };
            box.closed = true;
            polygons.push_back(box);
        }
        else
        {
            path_flatten(renderer.path, state.ctm, FLATTEN_TOLERANCE, polygons);
        }

        if (state.fill_space.kind == ColorSpaceKind::PATTERN)
        {
            if (!renderer.warned_patterns)
            {
                log_warning("pattern fills aren't drawn yet");
                renderer.warned_patterns = true;
            }
        }
        else
        {
            fill_polygons(renderer, polygons, rule, state.fill_color, state.fill_alpha);
        }
    }

    if (stroke && state.stroke_space.kind != ColorSpaceKind::PATTERN)
    {
        stroke_device(renderer, renderer.path, state.ctm, state.stroke_color, state.stroke_alpha);
    }

    if (renderer.clip_pending)
    {
        apply_clip(renderer);
        renderer.clip_pending = false;
    }
    path_clear(renderer.path);
}

static void fill_polygons(Renderer& renderer, const std::vector<FlatPath>& polygons, FillRule rule,
                          Color color, double alpha)
{
    raster_fill(*renderer.bitmap, polygons, rule, color, alpha, current_clip(renderer));
}

// Strokes path (in the space m maps to device pixels). With a uniform transform the stroke is
// built in device pixels; otherwise in user space and then transformed, so the pen is
// stretched the way the transform stretches it (§8.4.3.2).
static void stroke_device(Renderer& renderer, const Path& path, const Matrix& m, Color color,
                          double alpha)
{
    if (path.verbs.empty())
    {
        return;
    }

    const StrokeStyle& user_style = renderer.state.stroke;
    double scale = matrix_scale(m);
    std::vector<FlatPath> lines;
    std::vector<FlatPath> polygons;
    StrokeStyle style = user_style;

    bool thin = user_style.width * matrix_min_scale(m) < MIN_LINE_PIXELS;
    if (matrix_is_uniform(m) || scale <= 0.0 || thin)
    {
        path_flatten(path, m, FLATTEN_TOLERANCE, lines);
        style.width = std::fmax(user_style.width * scale, MIN_LINE_PIXELS);
        style.dash_phase = user_style.dash_phase * scale;
        for (double& dash : style.dashes)
        {
            dash *= scale;
        }
        stroke_polylines(lines, style, FLATTEN_TOLERANCE, polygons);
    }
    else
    {
        path_flatten(path, Matrix{}, FLATTEN_TOLERANCE / scale, lines);
        style.width = user_style.width;
        stroke_polylines(lines, style, FLATTEN_TOLERANCE / scale, polygons);
        for (FlatPath& polygon : polygons)
        {
            for (Point& p : polygon.points)
            {
                p = matrix_apply(m, p);
            }
        }
    }

    fill_polygons(renderer, polygons, FillRule::NONZERO, color, alpha);
}

// Rectangles aligned with the pixel grid just shrink the clip rectangle; anything else
// becomes a mask.
static void apply_clip(Renderer& renderer)
{
    GraphicsState& state = renderer.state;
    double rect[4];
    if (path_as_rect(renderer.path, state.ctm, rect))
    {
        IntRect pixels = { (int)std::floor(rect[0] + 0.5), (int)std::floor(rect[1] + 0.5),
                           (int)std::floor(rect[2] + 0.5), (int)std::floor(rect[3] + 0.5) };
        state.clip_rect = rect_intersect(state.clip_rect, pixels);
        return;
    }

    std::vector<FlatPath> polygons;
    path_flatten(renderer.path, state.ctm, FLATTEN_TOLERANCE, polygons);
    ClipMask mask;
    raster_clip_mask(renderer.bitmap->width, renderer.bitmap->height, polygons, renderer.clip_rule,
                     current_clip(renderer), mask.data, mask.rect);
    state.clip_rect = rect_intersect(state.clip_rect, mask.rect);

    // Masks are only added, so the current one is the newest. If no saved state uses it, the
    // new mask (already intersected with it) takes its place: a run of clips without q/Q
    // keeps one mask, not one per clip.
    bool shared = state.clip_mask < 0 || state.clip_mask != (int)renderer.masks.size() - 1;
    for (const GraphicsState& saved : renderer.stack)
    {
        shared = shared || saved.clip_mask == state.clip_mask;
    }
    if (!shared)
    {
        renderer.masks.back() = std::move(mask);
        return;
    }
    renderer.masks.push_back(std::move(mask));
    state.clip_mask = (int)renderer.masks.size() - 1;
}

// §8.4.3.6: [array] phase d.
static void set_dash(Renderer& renderer, const std::vector<PdfObject>& operands)
{
    if (operands.size() < 2 || operands[0].type != PdfType::ARRAY ||
        operands[0].items.size() > MAX_DASH_ENTRIES)
    {
        return;
    }

    StrokeStyle& stroke = renderer.state.stroke;
    stroke.dashes.clear();
    bool any_length = false;
    for (const PdfObject& item : operands[0].items)
    {
        double value = 0.0;
        if (pdf_get_number(&item, value))
        {
            stroke.dashes.push_back(value);
            any_length = any_length || value > 0.0;
        }
    }
    if (!any_length)
    {
        stroke.dashes.clear();
    }
    pdf_get_number(&operands[1], stroke.dash_phase);
}

// §8.4.5: the ExtGState entries we draw with.
static void apply_extended_state(Renderer& renderer, const PdfObject& resources,
                                 const std::string& name)
{
    const PdfObject* state_object = find_resource(renderer, resources, "ExtGState", name);
    if (state_object->type != PdfType::DICTIONARY)
    {
        return;
    }

    PdfDocument& document = *renderer.document;
    GraphicsState& state = renderer.state;
    double value = 0.0;
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "LW"), value))
    {
        state.stroke.width = value;
    }
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "ML"), value))
    {
        state.stroke.miter_limit = value;
    }
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "CA"), value))
    {
        state.stroke_alpha = std::clamp(value, 0.0, 1.0);
    }
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "ca"), value))
    {
        state.fill_alpha = std::clamp(value, 0.0, 1.0);
    }
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "LC"), value))
    {
        int cap = (int)value;
        state.stroke.cap =
            cap == 1 ? LineCap::ROUND : (cap == 2 ? LineCap::SQUARE : LineCap::BUTT);
    }
    if (pdf_get_number(pdf_dictionary_get_resolved(document, *state_object, "LJ"), value))
    {
        int join = (int)value;
        state.stroke.join =
            join == 1 ? LineJoin::ROUND : (join == 2 ? LineJoin::BEVEL : LineJoin::MITER);
    }

    const PdfObject* font = pdf_dictionary_get_resolved(document, *state_object, "Font");
    if (font->type == PdfType::ARRAY && font->items.size() == 2 &&
        pdf_get_number(&font->items[1], value))
    {
        const PdfObject* dictionary = pdf_resolve(document, &font->items[0]);
        if (dictionary->type == PdfType::DICTIONARY)
        {
            auto cached = renderer.cache->fonts.find(dictionary);
            if (cached == renderer.cache->fonts.end())
            {
                pdf_font_load(document, *dictionary, renderer.cache->font_files,
                              renderer.cache->fonts[dictionary]);
                cached = renderer.cache->fonts.find(dictionary);
            }
            state.font = &cached->second;
            state.font_size = value;
        }
    }
}

static void set_font(Renderer& renderer, const PdfObject& resources, const std::string& name,
                     double size)
{
    renderer.state.font_size = size;
    const PdfObject* dictionary = find_resource(renderer, resources, "Font", name);
    if (dictionary->type != PdfType::DICTIONARY)
    {
        log_warning("font resource /%s not found", name.c_str());
        renderer.state.font = nullptr;
        return;
    }

    auto cached = renderer.cache->fonts.find(dictionary);
    if (cached == renderer.cache->fonts.end())
    {
        pdf_font_load(*renderer.document, *dictionary, renderer.cache->font_files,
                      renderer.cache->fonts[dictionary]);
        cached = renderer.cache->fonts.find(dictionary);
    }
    renderer.state.font = &cached->second;
}

// §9.4.2: Td moves to the start of the next line, offset from the current line start.
static void move_text(Renderer& renderer, double x, double y)
{
    renderer.line_matrix = matrix_multiply(matrix_translate(x, y), renderer.line_matrix);
    renderer.text_matrix = renderer.line_matrix;
}

// §9.4.3–9.4.4: draw each glyph at the text position, then advance by its width plus spacing.
static void show_text(Renderer& renderer, const std::string& bytes)
{
    GraphicsState& state = renderer.state;
    PdfFont* font = state.font;
    if (font == nullptr)
    {
        return;
    }

    size_t position = 0;
    uint32_t code = 0;
    size_t used = 0;
    while ((used = pdf_font_next_code(*font, bytes, position, code)) > 0)
    {
        const Path* glyph = pdf_font_glyph(*font, code);
        if (glyph != nullptr && !glyph->verbs.empty())
        {
            draw_glyph(renderer, *glyph);
        }

        // Word spacing applies to the single-byte code 32 only (§9.3.3).
        bool word_space = used == 1 && code == 32;
        double advance = (pdf_font_advance(*font, code) * state.font_size + state.char_spacing +
                          (word_space ? state.word_spacing : 0.0)) *
                         state.horizontal_scale;
        renderer.text_matrix =
            matrix_multiply(matrix_translate(advance, 0.0), renderer.text_matrix);
        position += used;
    }
}

// §9.4.3: TJ numbers move the next glyph left by number/1000 of the font size.
static void show_text_array(Renderer& renderer, const PdfObject& array)
{
    const GraphicsState& state = renderer.state;
    for (const PdfObject& item : array.items)
    {
        if (item.type == PdfType::STRING)
        {
            show_text(renderer, item.text);
            continue;
        }

        double adjust = 0.0;
        if (pdf_get_number(&item, adjust))
        {
            double shift = -adjust / 1000.0 * state.font_size * state.horizontal_scale;
            renderer.text_matrix =
                matrix_multiply(matrix_translate(shift, 0.0), renderer.text_matrix);
        }
    }
}

// Glyph outline (text space, 1 = font size) -> text rendering matrix (§9.4.2) -> device.
static void draw_glyph(Renderer& renderer, const Path& glyph)
{
    const GraphicsState& state = renderer.state;
    int mode = state.text_mode;
    if (mode == TEXT_MODE_INVISIBLE || mode == TEXT_MODE_CLIP_ONLY)
    {
        return;
    }

    Matrix text_space = {
        state.font_size * state.horizontal_scale, 0.0, 0.0, state.font_size, 0.0, state.rise
    };
    Matrix to_device =
        matrix_multiply(matrix_multiply(text_space, renderer.text_matrix), state.ctm);

    // Modes 0, 2, 4, 6 fill; 1, 2, 5, 6 stroke (§9.3.6).
    bool fill = mode == 0 || mode == 2 || mode == 4 || mode == 6;
    bool stroke = mode == 1 || mode == 2 || mode == 5 || mode == 6;
    if (fill)
    {
        std::vector<FlatPath> polygons;
        path_flatten(glyph, to_device, FLATTEN_TOLERANCE, polygons);
        fill_polygons(renderer, polygons, FillRule::NONZERO, state.fill_color, state.fill_alpha);
    }
    if (stroke)
    {
        // The pen is in user space: build the glyph there, then stroke with the CTM.
        Path user_glyph = glyph;
        Matrix to_user = matrix_multiply(text_space, renderer.text_matrix);
        for (Point& p : user_glyph.points)
        {
            p = matrix_apply(to_user, p);
        }
        stroke_device(renderer, user_glyph, state.ctm, state.stroke_color, state.stroke_alpha);
    }
}

// §7.8.3: resources are grouped by category (/Font, /XObject, ...) and named.
static const PdfObject* find_resource(Renderer& renderer, const PdfObject& resources,
                                      const char* category, const std::string& name)
{
    PdfDocument& document = *renderer.document;
    const PdfObject* group = pdf_dictionary_get_resolved(document, resources, category);
    if (group->type != PdfType::DICTIONARY)
    {
        return pdf_resolve(document, nullptr);
    }
    return pdf_dictionary_get_resolved(document, *group, name);
}

// §8.6.8: setting a colour space also resets the colour to its initial value.
static void set_color_space(Renderer& renderer, const PdfObject& resources,
                            const std::string& name, bool fill)
{
    PdfObject name_object = pdf_make_name(name);
    const PdfObject* named = &name_object;
    if (name != "DeviceGray" && name != "DeviceRGB" && name != "DeviceCMYK" && name != "Pattern" &&
        name != "G" && name != "RGB" && name != "CMYK")
    {
        named = find_resource(renderer, resources, "ColorSpace", name);
    }

    // Initial colours: black, i.e. zeros, except K = 1 for CMYK and full tint for Separation.
    ColorSpace space = parse_color_space(renderer, named);
    double initial[MAX_COLOR_COMPONENTS] = {};
    if (space.kind == ColorSpaceKind::SEPARATION)
    {
        initial[0] = 1.0;
    }
    if (space.kind == ColorSpaceKind::CMYK)
    {
        initial[3] = 1.0;
    }

    GraphicsState& state = renderer.state;
    if (fill)
    {
        state.fill_space = space;
        state.fill_color = to_rgb(space, initial);
    }
    else
    {
        state.stroke_space = space;
        state.stroke_color = to_rgb(space, initial);
    }
}

// §8.6: device spaces, ICC-based by component count, Indexed, Separation/DeviceN as gray,
// Pattern (not drawn yet).
static ColorSpace parse_color_space(Renderer& renderer, const PdfObject* object)
{
    PdfDocument& document = *renderer.document;
    ColorSpace space;
    object = pdf_resolve(document, object);

    std::string family;
    const PdfObject* argument = nullptr;
    if (object->type == PdfType::NAME)
    {
        family = object->text;
    }
    else if (object->type == PdfType::ARRAY && !object->items.empty() &&
             object->items[0].type == PdfType::NAME)
    {
        family = object->items[0].text;
        if (object->items.size() > 1)
        {
            argument = pdf_resolve(document, &object->items[1]);
        }
    }

    if (family == "DeviceRGB" || family == "RGB" || family == "CalRGB" || family == "Lab")
    {
        space.kind = ColorSpaceKind::RGB;
        space.components = 3;
    }
    else if (family == "DeviceCMYK" || family == "CMYK")
    {
        space.kind = ColorSpaceKind::CMYK;
        space.components = 4;
    }
    else if (family == "ICCBased" && argument != nullptr && argument->type == PdfType::STREAM)
    {
        int64_t components = 1;
        pdf_get_int(pdf_dictionary_get_resolved(document, *argument, "N"), components);
        space.components = (int)std::clamp(components, (int64_t)1, (int64_t)4);
        space.kind = components == 4
                         ? ColorSpaceKind::CMYK
                         : (components == 3 ? ColorSpaceKind::RGB : ColorSpaceKind::GRAY);
    }
    else if ((family == "Indexed" || family == "I") && object->items.size() >= 4)
    {
        ColorSpace base = parse_color_space(renderer, &object->items[1]);
        int64_t high = 0;
        pdf_get_int(pdf_resolve(document, &object->items[2]), high);
        const PdfObject* lookup = pdf_resolve(document, &object->items[3]);
        space.kind = ColorSpaceKind::INDEXED;
        space.components = 1;
        space.base = base.kind;
        space.base_components = base.components;
        space.high = (int)std::clamp(high, (int64_t)0, (int64_t)MAX_INDEXED_HIGH);
        if (lookup->type == PdfType::STRING)
        {
            space.lookup.assign(lookup->text.begin(), lookup->text.end());
        }
        else if (lookup->type == PdfType::STREAM)
        {
            pdf_document_decode_stream(document, *lookup, space.lookup);
        }
    }
    else if (family == "Separation" || family == "DeviceN")
    {
        space.kind = ColorSpaceKind::SEPARATION;
        space.components = 1;
        if (family == "DeviceN" && argument != nullptr && argument->type == PdfType::ARRAY)
        {
            space.components = (int)std::min(argument->items.size(), (size_t)MAX_COLOR_COMPONENTS);
        }
    }
    else if (family == "Pattern")
    {
        space.kind = ColorSpaceKind::PATTERN;
        space.components = 0;
    }
    return space;
}

static void set_color(Renderer& renderer, const std::vector<PdfObject>& operands, bool fill)
{
    GraphicsState& state = renderer.state;
    const ColorSpace& space = fill ? state.fill_space : state.stroke_space;
    if (space.kind == ColorSpaceKind::PATTERN)
    {
        return;
    }

    double values[MAX_COLOR_COMPONENTS] = {};
    size_t count = (size_t)space.components;
    if (count > (size_t)MAX_COLOR_COMPONENTS || operands.size() < count)
    {
        return;
    }
    for (size_t i = 0; i < count; i++)
    {
        if (!pdf_get_number(&operands[i], values[i]))
        {
            return;
        }
    }

    Color color = to_rgb(space, values);
    if (fill)
    {
        state.fill_color = color;
    }
    else
    {
        state.stroke_color = color;
    }
}

static Color to_rgb(const ColorSpace& space, const double* values)
{
    Color color;
    switch (space.kind)
    {
        case ColorSpaceKind::GRAY:
            color = { values[0], values[0], values[0] };
            break;

        case ColorSpaceKind::RGB:
            color = { values[0], values[1], values[2] };
            break;

        case ColorSpaceKind::CMYK:
            // Naive conversion (§10.3.5 without a colour profile).
            color = { (1.0 - values[0]) * (1.0 - values[3]), (1.0 - values[1]) * (1.0 - values[3]),
                      (1.0 - values[2]) * (1.0 - values[3]) };
            break;

        case ColorSpaceKind::INDEXED:
        {
            int index = std::clamp((int)values[0], 0, space.high);
            double base_values[MAX_COLOR_COMPONENTS] = {};
            for (int i = 0; i < space.base_components && i < MAX_COLOR_COMPONENTS; i++)
            {
                size_t position = (size_t)index * (size_t)space.base_components + (size_t)i;
                base_values[i] =
                    position < space.lookup.size() ? space.lookup[position] / 255.0 : 0.0;
            }
            ColorSpace base;
            base.kind = space.base;
            base.components = space.base_components;
            return to_rgb(base, base_values);
        }

        case ColorSpaceKind::SEPARATION:
        {
            // Tint 1 is full ink: drawn as black.
            double tint = 0.0;
            for (int i = 0; i < space.components; i++)
            {
                tint = std::fmax(tint, values[i]);
            }
            color = { 1.0 - tint, 1.0 - tint, 1.0 - tint };
            break;
        }

        case ColorSpaceKind::PATTERN:
            break;
    }

    color.r = std::clamp(color.r, 0.0, 1.0);
    color.g = std::clamp(color.g, 0.0, 1.0);
    color.b = std::clamp(color.b, 0.0, 1.0);
    return color;
}

static void draw_xobject(Renderer& renderer, const PdfObject& resources, const std::string& name)
{
    const PdfObject* xobject = find_resource(renderer, resources, "XObject", name);
    if (xobject->type != PdfType::STREAM)
    {
        return;
    }

    const PdfObject* subtype =
        pdf_dictionary_get_resolved(*renderer.document, *xobject, "Subtype");
    if (pdf_is_name(subtype, "Form"))
    {
        draw_form(renderer, *xobject, resources);
        return;
    }
    if (pdf_is_name(subtype, "Image"))
    {
        draw_image(renderer, resources, *xobject, true);
    }
}

// §8.10: a form is drawn in its own graphics state, through its /Matrix, clipped to /BBox,
// with its own resources (or its parent's).
static void draw_form(Renderer& renderer, const PdfObject& form, const PdfObject& parent_resources)
{
    // A form needs a saved state of its own to return to; past the saved-state limit (only
    // crafted content gets there) it isn't drawn rather than leaking its matrix and clip.
    if ((int)renderer.open_forms.size() >= MAX_FORM_DEPTH ||
        renderer.stack.size() >= MAX_SAVED_STATES ||
        std::find(renderer.open_forms.begin(), renderer.open_forms.end(), &form) !=
            renderer.open_forms.end())
    {
        return;
    }
    if (renderer.forms_drawn >= MAX_FORMS_DRAWN)
    {
        if (!renderer.warned_forms)
        {
            log_warning("more than %d forms on one page; the rest aren't drawn", MAX_FORMS_DRAWN);
            renderer.warned_forms = true;
        }
        return;
    }
    renderer.forms_drawn++;

    PdfDocument& document = *renderer.document;
    std::vector<uint8_t> content;
    if (!pdf_document_decode_stream(document, form, content))
    {
        return;
    }

    push_state(renderer);
    renderer.open_forms.push_back(&form);

    const PdfObject* matrix = pdf_dictionary_get_resolved(document, form, "Matrix");
    if (matrix->type == PdfType::ARRAY && matrix->items.size() == 6)
    {
        double values[6] = {};
        for (size_t i = 0; i < 6; i++)
        {
            pdf_get_number(pdf_resolve(document, &matrix->items[i]), values[i]);
        }
        Matrix m = { values[0], values[1], values[2], values[3], values[4], values[5] };
        renderer.state.ctm = matrix_multiply(m, renderer.state.ctm);
    }

    double box[4];
    if (read_rect(document, pdf_dictionary_get(form, "BBox"), box))
    {
        Path saved = renderer.path;
        path_clear(renderer.path);
        path_rect(renderer.path, box[0], box[1], box[2] - box[0], box[3] - box[1]);
        renderer.clip_rule = FillRule::NONZERO;
        apply_clip(renderer);
        renderer.path = saved;
    }

    const PdfObject* resources = pdf_dictionary_get_resolved(document, form, "Resources");
    const PdfObject& used_resources =
        resources->type == PdfType::DICTIONARY ? *resources : parent_resources;
    Matrix saved_text = renderer.text_matrix;
    Matrix saved_line = renderer.line_matrix;
    size_t saved_floor = renderer.stack_floor;
    size_t saved_ignored = renderer.ignored_saves;
    renderer.stack_floor = renderer.stack.size();
    renderer.ignored_saves = 0;
    GraphicsState form_state = renderer.state;
    run_content(renderer, content, used_resources);
    renderer.stack.resize(renderer.stack_floor);
    renderer.state = form_state;
    renderer.stack_floor = saved_floor;
    renderer.ignored_saves = saved_ignored;
    renderer.text_matrix = saved_text;
    renderer.line_matrix = saved_line;

    renderer.open_forms.pop_back();
    pop_state(renderer);
}

// §8.9: an image is drawn onto the unit square of user space, through the CTM, with the fill
// alpha. Image XObjects are decoded once per cache; inline images and image masks (which take
// the current fill colour) each time.
static void draw_image(Renderer& renderer, const PdfObject& resources, const PdfObject& image,
                       bool cacheable)
{
    PdfDocument& document = *renderer.document;
    const PdfObject* mask_flag = pdf_dictionary_get_resolved(document, image, "ImageMask");
    bool is_mask = mask_flag->type == PdfType::BOOL && mask_flag->boolean;
    cacheable = cacheable && !is_mask;

    RenderImage decoded;
    const RenderImage* use = &decoded;
    if (cacheable)
    {
        // An image whose colour space is a resource name decodes differently under other
        // resources: then it is decoded again.
        RenderCache& cache = *renderer.cache;
        auto found = cache.images.find(&image);
        if (found != cache.images.end() && found->second.resources != nullptr &&
            found->second.resources != &resources)
        {
            cache.image_bytes -= found->second.pixels.size();
            cache.images.erase(found);
            found = cache.images.end();
        }
        if (found == cache.images.end())
        {
            RenderImage fresh;
            decode_image(renderer, resources, image, fresh);
            if (cache.image_bytes + fresh.pixels.size() > MAX_CACHED_IMAGE_BYTES)
            {
                cache.images.clear(); // rare: start again rather than grow without end
                cache.image_bytes = 0;
            }
            cache.image_bytes += fresh.pixels.size();
            found = cache.images.emplace(&image, std::move(fresh)).first;
        }
        use = &found->second;
    }
    else
    {
        decode_image(renderer, resources, image, decoded);
    }
    if (use->pixels.empty())
    {
        return;
    }
    raster_image(*renderer.bitmap, use->pixels.data(), use->width, use->height, renderer.state.ctm,
                 renderer.state.fill_alpha, current_clip(renderer));
}

// §8.9.5: the samples (after the stream's filters, e.g. DCTDecode) mapped through /Decode and
// the colour space to RGB, with alpha from /SMask (§11.6.5.3), an explicit /Mask (§8.9.6.3) or
// a colour key (§8.9.6.4). An image mask (§8.9.6.2) paints the fill colour where its samples
// are 0. Returns false (out empty) if the image can't be decoded.
static bool decode_image(Renderer& renderer, const PdfObject& resources, const PdfObject& image,
                         RenderImage& out)
{
    PdfDocument& document = *renderer.document;
    out = RenderImage{};
    int64_t width = 0;
    int64_t height = 0;
    int64_t bits = 0;
    pdf_get_int(pdf_dictionary_get_resolved(document, image, "Width"), width);
    pdf_get_int(pdf_dictionary_get_resolved(document, image, "Height"), height);
    pdf_get_int(pdf_dictionary_get_resolved(document, image, "BitsPerComponent"), bits);
    const PdfObject* mask_flag = pdf_dictionary_get_resolved(document, image, "ImageMask");
    bool is_mask = mask_flag->type == PdfType::BOOL && mask_flag->boolean;
    // Each side checked before multiplying, so huge sizes can't overflow the product.
    if (width <= 0 || height <= 0 || width > MAX_IMAGE_PIXELS || height > MAX_IMAGE_PIXELS ||
        width > MAX_IMAGE_PIXELS / height)
    {
        return false;
    }

    // Filters we don't decode: noted once per page, not as errors per image.
    const PdfObject* filter = pdf_dictionary_get_resolved(document, image, "Filter");
    const PdfObject* last_filter = filter->type == PdfType::ARRAY && !filter->items.empty()
                                       ? pdf_resolve(document, &filter->items.back())
                                       : filter;
    const char* unsupported[] = { "JPXDecode", "JBIG2Decode", "CCITTFaxDecode", "CCF" };
    for (const char* name : unsupported)
    {
        if (pdf_is_name(last_filter, name))
        {
            if (!renderer.warned_images)
            {
                log_warning("images with %s aren't drawn yet", name);
                renderer.warned_images = true;
            }
            return false;
        }
    }

    std::vector<uint8_t> data;
    if (!pdf_document_decode_stream(document, image, data))
    {
        return false;
    }

    ColorSpace space;
    int components = 1;
    if (is_mask)
    {
        bits = 1;
    }
    else
    {
        const PdfObject* named = pdf_dictionary_get_resolved(document, image, "ColorSpace");
        space = image_color_space(renderer, resources, named);
        bool device = pdf_is_name(named, "DeviceGray") || pdf_is_name(named, "DeviceRGB") ||
                      pdf_is_name(named, "DeviceCMYK") || pdf_is_name(named, "G") ||
                      pdf_is_name(named, "RGB") || pdf_is_name(named, "CMYK");
        if (named->type == PdfType::NAME && !device)
        {
            out.resources = &resources;
        }
        components = space.components;
        if (bits == 0 &&
            (pdf_is_name(last_filter, "DCTDecode") || pdf_is_name(last_filter, "DCT")))
        {
            bits = 8;
        }
    }
    if (components < 1 || components > 4 ||
        (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16))
    {
        return false;
    }

    int64_t row_bytes = (width * components * bits + 7) / 8;
    if ((int64_t)data.size() < row_bytes * height)
    {
        data.resize((size_t)(row_bytes * height), 0); // short data: the rest stays 0
    }

    // §8.9.5.2: /Decode maps each sample's range to the colour space's.
    double max_value = (double)((1LL << bits) - 1);
    double low[4] = { 0.0, 0.0, 0.0, 0.0 };
    double high[4] = { 1.0, 1.0, 1.0, 1.0 };
    if (space.kind == ColorSpaceKind::INDEXED && !is_mask)
    {
        high[0] = max_value;
    }
    const PdfObject* decode = pdf_dictionary_get_resolved(document, image, "Decode");
    if (decode->type == PdfType::ARRAY && decode->items.size() >= 2 * (size_t)components)
    {
        for (int i = 0; i < components; i++)
        {
            pdf_get_number(pdf_resolve(document, &decode->items[2 * (size_t)i]), low[i]);
            pdf_get_number(pdf_resolve(document, &decode->items[2 * (size_t)i + 1]), high[i]);
        }
    }

    // Masks: a soft mask, an explicit stencil, or colour-key ranges on the raw samples.
    std::vector<uint8_t> alpha;
    int alpha_width = 0;
    int alpha_height = 0;
    int64_t key_ranges[8] = {};
    bool has_key = false;
    const PdfObject* soft = pdf_dictionary_get_resolved(document, image, "SMask");
    const PdfObject* explicit_mask = pdf_dictionary_get_resolved(document, image, "Mask");
    if (!is_mask && soft->type == PdfType::STREAM)
    {
        read_mask(renderer, *soft, false, alpha_width, alpha_height, alpha);
    }
    else if (!is_mask && explicit_mask->type == PdfType::STREAM)
    {
        read_mask(renderer, *explicit_mask, true, alpha_width, alpha_height, alpha);
    }
    else if (!is_mask && explicit_mask->type == PdfType::ARRAY &&
             explicit_mask->items.size() >= 2 * (size_t)components)
    {
        has_key = true;
        for (int i = 0; i < 2 * components; i++)
        {
            pdf_get_int(pdf_resolve(document, &explicit_mask->items[(size_t)i]), key_ranges[i]);
        }
    }

    // One-component images (grey, indexed, separations) map each possible sample through a
    // table instead of converting every pixel.
    std::vector<Color> table;
    if (components == 1 && bits <= 8 && !is_mask)
    {
        for (int64_t raw = 0; raw <= (int64_t)max_value; raw++)
        {
            double value = low[0] + raw * (high[0] - low[0]) / max_value;
            table.push_back(to_rgb(space, &value));
        }
    }

    // 8-bit RGB with the default /Decode is already what we draw: copied as it is.
    bool direct_rgb = !is_mask && space.kind == ColorSpaceKind::RGB && components == 3 &&
                      bits == 8 && low[0] == 0.0 && low[1] == 0.0 && low[2] == 0.0 &&
                      high[0] == 1.0 && high[1] == 1.0 && high[2] == 1.0;

    out.width = (int)width;
    out.height = (int)height;
    out.pixels.assign((size_t)width * (size_t)height * 4, 255);
    Color fill = renderer.state.fill_color;
    for (int64_t y = 0; y < height; y++)
    {
        const uint8_t* row = &data[(size_t)(y * row_bytes)];
        uint8_t* target = &out.pixels[(size_t)(y * width) * 4];
        for (int64_t x = 0; x < width; x++, target += 4)
        {
            uint32_t raw[4] = {};
            double values[4] = {};
            uint32_t full[4] = {}; // as stored, for colour keys
            for (int i = 0; i < components; i++)
            {
                full[i] = read_sample(row, x * components + i, (int)bits);
                // 16-bit samples: the high byte is plenty for the screen.
                raw[i] = bits == 16 ? full[i] >> 8 : full[i];
            }
            double scale = bits == 16 ? 255.0 : max_value;
            for (int i = 0; i < components; i++)
            {
                values[i] = low[i] + raw[i] * (high[i] - low[i]) / scale;
            }

            Color color;
            if (is_mask)
            {
                color = fill;
                target[3] = values[0] < 0.5 ? 255 : 0;
            }
            else if (!table.empty())
            {
                color = table[raw[0]];
            }
            else if (direct_rgb)
            {
                target[0] = (uint8_t)raw[0];
                target[1] = (uint8_t)raw[1];
                target[2] = (uint8_t)raw[2];
            }
            else
            {
                color = to_rgb(space, values);
            }
            if (!direct_rgb || is_mask)
            {
                target[0] = (uint8_t)(color.r * 255.0 + 0.5);
                target[1] = (uint8_t)(color.g * 255.0 + 0.5);
                target[2] = (uint8_t)(color.b * 255.0 + 0.5);
            }

            if (has_key)
            {
                bool inside = true;
                for (int i = 0; i < components; i++)
                {
                    int64_t sample = (int64_t)full[i];
                    inside =
                        inside && sample >= key_ranges[2 * i] && sample <= key_ranges[2 * i + 1];
                }
                target[3] = inside ? 0 : 255;
            }
            else if (!alpha.empty())
            {
                // The mask may have its own size: take the sample under this pixel.
                int64_t mask_x = x * alpha_width / width;
                int64_t mask_y = y * alpha_height / height;
                target[3] = alpha[(size_t)(mask_y * alpha_width + mask_x)];
            }
        }
    }
    return true;
}

// A soft mask (grey levels, §11.6.5.3) or an explicit stencil mask (1 = masked out,
// §8.9.6.3) as opacity values 0-255.
static bool read_mask(Renderer& renderer, const PdfObject& mask, bool stencil, int& width,
                      int& height, std::vector<uint8_t>& values)
{
    PdfDocument& document = *renderer.document;
    int64_t mask_width = 0;
    int64_t mask_height = 0;
    int64_t bits = stencil ? 1 : 8;
    pdf_get_int(pdf_dictionary_get_resolved(document, mask, "Width"), mask_width);
    pdf_get_int(pdf_dictionary_get_resolved(document, mask, "Height"), mask_height);
    pdf_get_int(pdf_dictionary_get_resolved(document, mask, "BitsPerComponent"), bits);
    std::vector<uint8_t> data;
    if (mask_width <= 0 || mask_height <= 0 || mask_width > MAX_IMAGE_PIXELS ||
        mask_height > MAX_IMAGE_PIXELS || mask_width > MAX_IMAGE_PIXELS / mask_height ||
        (bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) ||
        !pdf_document_decode_stream(document, mask, data))
    {
        return false;
    }
    int64_t row_bytes = (mask_width * bits + 7) / 8;
    if ((int64_t)data.size() < row_bytes * mask_height)
    {
        data.resize((size_t)(row_bytes * mask_height), 0);
    }
    double low = 0.0;
    double high = 1.0;
    const PdfObject* decode = pdf_dictionary_get_resolved(document, mask, "Decode");
    if (decode->type == PdfType::ARRAY && decode->items.size() >= 2)
    {
        pdf_get_number(pdf_resolve(document, &decode->items[0]), low);
        pdf_get_number(pdf_resolve(document, &decode->items[1]), high);
    }

    double max_value = (double)((1LL << bits) - 1);
    width = (int)mask_width;
    height = (int)mask_height;
    values.assign((size_t)(mask_width * mask_height), 255);
    for (int64_t y = 0; y < mask_height; y++)
    {
        const uint8_t* row = &data[(size_t)(y * row_bytes)];
        for (int64_t x = 0; x < mask_width; x++)
        {
            double value = low + read_sample(row, x, (int)bits) * (high - low) / max_value;
            uint8_t opacity = stencil ? (value >= 0.5 ? 0 : 255)
                                      : (uint8_t)(std::clamp(value, 0.0, 1.0) * 255.0 + 0.5);
            values[(size_t)(y * mask_width + x)] = opacity;
        }
    }
    return true;
}

// An image's colour space: a name of the resources' /ColorSpace, or one given directly.
static ColorSpace image_color_space(Renderer& renderer, const PdfObject& resources,
                                    const PdfObject* object)
{
    object = pdf_resolve(*renderer.document, object);
    const char* direct[] = { "DeviceGray", "DeviceRGB", "DeviceCMYK", "G", "RGB", "CMYK" };
    if (object->type == PdfType::NAME)
    {
        bool is_direct = false;
        for (const char* name : direct)
        {
            is_direct = is_direct || object->text == name;
        }
        if (!is_direct)
        {
            const PdfObject* named =
                find_resource(renderer, resources, "ColorSpace", object->text);
            if (!pdf_is_null(named))
            {
                object = named;
            }
        }
    }
    return parse_color_space(renderer, object);
}

// The sample at index (in samples, not bytes) of a row of bits-per-sample values, most
// significant bit first (§8.9.5.1).
static uint32_t read_sample(const uint8_t* row, int64_t index, int bits)
{
    switch (bits)
    {
        case 8:
            return row[index];
        case 16:
            return (uint32_t)((row[2 * index] << 8) | row[2 * index + 1]);
        default:
        {
            int64_t bit = index * bits;
            int shift = 8 - bits - (int)(bit % 8);
            return (uint32_t)((row[bit / 8] >> shift) & ((1 << bits) - 1));
        }
    }
}

// §8.9.7: BI, then key-value pairs with abbreviated keys, then ID, one white-space byte, the
// data, and EI. The keys are spelled out so the image reads like an XObject; the data's end is
// /L (if given) or the first EI between white space.
static bool read_inline_image(PdfLexer& lexer, PdfObject& image)
{
    image = pdf_make_dictionary();
    image.type = PdfType::STREAM;
    bool found_id = false;
    for (size_t pairs = 0; pairs <= MAX_INLINE_IMAGE_KEYS; pairs++)
    {
        size_t before = lexer.position;
        PdfToken token;
        if (!pdf_lexer_next(lexer, token))
        {
            return false;
        }
        if (pdf_token_is_keyword(token, "ID"))
        {
            found_id = true;
            break;
        }
        if (pairs == MAX_INLINE_IMAGE_KEYS)
        {
            break; // too many keys: not an image we read
        }
        lexer.position = before;
        PdfObject key;
        PdfObject value;
        if (!pdf_parse_object(lexer, key) || key.type != PdfType::NAME ||
            !pdf_parse_object(lexer, value))
        {
            skip_inline_image(lexer);
            return false;
        }
        std::string name = key.text;
        for (const Abbreviation& abbreviation : INLINE_KEYS)
        {
            if (name == abbreviation.short_name)
            {
                name = abbreviation.full_name;
            }
        }
        pdf_dictionary_set(image, name, value);
    }

    if (!found_id)
    {
        skip_inline_image(lexer);
        return false;
    }
    size_t start = lexer.position + 1; // one white-space byte follows ID
    int64_t length = 0;
    if (pdf_get_int(pdf_dictionary_get(image, "Length"), length) && length >= 0 &&
        start + (size_t)length <= lexer.len)
    {
        image.stream.assign(lexer.data + start, lexer.data + start + length);
        lexer.position = start + (size_t)length;
        // Past the data, the EI keyword.
        PdfToken token;
        size_t before = lexer.position;
        if (!pdf_lexer_next(lexer, token) || !pdf_token_is_keyword(token, "EI"))
        {
            lexer.position = before;
        }
        return true;
    }
    size_t data_start = start;
    size_t position = data_start;
    while (position + 1 < lexer.len)
    {
        bool before_ok = position > 0 && pdf_is_whitespace(lexer.data[position - 1]);
        bool after_ok = position + 2 >= lexer.len || pdf_is_whitespace(lexer.data[position + 2]) ||
                        pdf_is_delimiter(lexer.data[position + 2]);
        if (lexer.data[position] == 'E' && lexer.data[position + 1] == 'I' && before_ok &&
            after_ok)
        {
            size_t data_end = position - 1; // the white space before EI isn't data
            image.stream.assign(lexer.data + data_start,
                                lexer.data + std::max(data_start, data_end));
            lexer.position = position + 2;
            return true;
        }
        position++;
    }
    lexer.position = lexer.len;
    return false;
}

// §8.9.7: BI <key value pairs> ID <binary data> EI. The data length isn't stored, so find "EI"
// between whitespace.
static void skip_inline_image(PdfLexer& lexer)
{
    PdfToken token;
    while (pdf_lexer_next(lexer, token))
    {
        if (pdf_token_is_keyword(token, "ID"))
        {
            break;
        }
    }

    size_t position = lexer.position + 1; // one whitespace byte follows ID
    while (position + 1 < lexer.len)
    {
        bool before_ok = pdf_is_whitespace(lexer.data[position - 1]);
        bool after_ok = position + 2 >= lexer.len || pdf_is_whitespace(lexer.data[position + 2]) ||
                        pdf_is_delimiter(lexer.data[position + 2]);
        if (lexer.data[position] == 'E' && lexer.data[position + 1] == 'I' && before_ok &&
            after_ok)
        {
            lexer.position = position + 2;
            return;
        }
        position++;
    }
    lexer.position = lexer.len;
}

// §12.5.5: each visible annotation's normal appearance, its /BBox (through /Matrix) fitted to
// /Rect.
static void draw_annotations(Renderer& renderer, const PdfPage& page, const Matrix& page_matrix)
{
    PdfDocument& document = *renderer.document;
    const PdfObject* page_object = pdf_document_get(document, page.number);
    const PdfObject* annotations = pdf_dictionary_get_resolved(document, *page_object, "Annots");
    if (annotations->type != PdfType::ARRAY)
    {
        return;
    }

    // Annotations (our own stamps among them) get a form budget of their own, whatever the
    // page content used.
    renderer.forms_drawn = 0;
    for (const PdfObject& item : annotations->items)
    {
        const PdfObject* annotation = pdf_resolve(document, &item);
        if (annotation->type == PdfType::DICTIONARY)
        {
            draw_annotation(renderer, *annotation, page_matrix);
        }
    }
}

// One annotation's normal appearance: its /BBox (through /Matrix) fitted to /Rect.
static void draw_annotation(Renderer& renderer, const PdfObject& annotation_object,
                            const Matrix& page_matrix)
{
    PdfDocument& document = *renderer.document;
    const PdfObject* annotation = &annotation_object;
    {
        int64_t flags = 0;
        pdf_get_int(pdf_dictionary_get_resolved(document, *annotation, "F"), flags);
        if ((flags & (ANNOTATION_HIDDEN | ANNOTATION_NO_VIEW)) != 0)
        {
            return;
        }

        const PdfObject* appearances = pdf_dictionary_get_resolved(document, *annotation, "AP");
        if (appearances->type != PdfType::DICTIONARY)
        {
            return;
        }
        const PdfObject* normal = pdf_dictionary_get_resolved(document, *appearances, "N");
        if (normal->type == PdfType::DICTIONARY)
        {
            // Appearance states (checkboxes etc.): /AS picks one.
            const PdfObject* state = pdf_dictionary_get_resolved(document, *annotation, "AS");
            normal = state->type == PdfType::NAME
                         ? pdf_dictionary_get_resolved(document, *normal, state->text)
                         : pdf_resolve(document, nullptr);
        }
        if (normal->type != PdfType::STREAM)
        {
            return;
        }

        double rect[4];
        double box[4];
        if (!read_rect(document, pdf_dictionary_get(*annotation, "Rect"), rect) ||
            !read_rect(document, pdf_dictionary_get(*normal, "BBox"), box))
        {
            return;
        }

        // Transform the box corners by the form matrix and take their bounds.
        Matrix form_matrix;
        const PdfObject* matrix = pdf_dictionary_get_resolved(document, *normal, "Matrix");
        if (matrix->type == PdfType::ARRAY && matrix->items.size() == 6)
        {
            double values[6] = {};
            for (size_t i = 0; i < 6; i++)
            {
                pdf_get_number(pdf_resolve(document, &matrix->items[i]), values[i]);
            }
            form_matrix = { values[0], values[1], values[2], values[3], values[4], values[5] };
        }
        Point corners[4] = {
            { box[0], box[1] }, { box[2], box[1] }, { box[2], box[3] }, { box[0], box[3] }
        };
        double min_x = 1e300;
        double min_y = 1e300;
        double max_x = -1e300;
        double max_y = -1e300;
        for (Point corner : corners)
        {
            Point p = matrix_apply(form_matrix, corner);
            min_x = std::fmin(min_x, p.x);
            min_y = std::fmin(min_y, p.y);
            max_x = std::fmax(max_x, p.x);
            max_y = std::fmax(max_y, p.y);
        }
        if (max_x - min_x <= 0.0 || max_y - min_y <= 0.0)
        {
            return;
        }

        Matrix fit = { (rect[2] - rect[0]) / (max_x - min_x), 0.0, 0.0,
                       (rect[3] - rect[1]) / (max_y - min_y), 0.0, 0.0 };
        fit.e = rect[0] - min_x * fit.a;
        fit.f = rect[1] - min_y * fit.d;

        // Each annotation starts from a fresh graphics state. The page's state is saved on the
        // stack, so the clip mask it uses can't be freed while the annotation is drawn.
        push_state(renderer);
        size_t saved_floor = renderer.stack_floor;
        renderer.stack_floor = renderer.stack.size();
        renderer.state = GraphicsState{};
        renderer.state.ctm = matrix_multiply(fit, page_matrix);
        renderer.state.clip_rect =
            IntRect{ 0, 0, renderer.bitmap->width, renderer.bitmap->height };
        PdfObject empty_resources = pdf_make_dictionary();
        draw_form(renderer, *normal, empty_resources);
        renderer.stack.resize(renderer.stack_floor);
        renderer.stack_floor = saved_floor;
        pop_state(renderer);
    }
}

// Hidden and NoView annotations aren't shown (§12.5.3).
static bool annotation_visible(PdfDocument& document, const PdfObject& annotation)
{
    int64_t flags = 0;
    pdf_get_int(pdf_dictionary_get_resolved(document, annotation, "F"), flags);
    return (flags & (ANNOTATION_HIDDEN | ANNOTATION_NO_VIEW)) == 0;
}

static bool read_rect(PdfDocument& document, const PdfObject* object, double rect[4])
{
    const PdfObject* array = pdf_resolve(document, object);
    if (array->type != PdfType::ARRAY || array->items.size() != 4)
    {
        return false;
    }

    double values[4] = {};
    for (size_t i = 0; i < 4; i++)
    {
        if (!pdf_get_number(pdf_resolve(document, &array->items[i]), values[i]))
        {
            return false;
        }
    }
    rect[0] = std::fmin(values[0], values[2]);
    rect[1] = std::fmin(values[1], values[3]);
    rect[2] = std::fmax(values[0], values[2]);
    rect[3] = std::fmax(values[1], values[3]);
    return true;
}

static void push_state(Renderer& renderer)
{
    if (renderer.stack.size() >= MAX_SAVED_STATES)
    {
        renderer.ignored_saves++;
        return;
    }
    renderer.stack.push_back(renderer.state);
}

// An unbalanced Q is ignored rather than popping states that aren't the content's own. Masks
// that no state uses any more are freed (masks are only added, so they are the newest ones).
static void pop_state(Renderer& renderer)
{
    if (renderer.ignored_saves > 0)
    {
        renderer.ignored_saves--;
        return;
    }
    if (renderer.stack.size() <= renderer.stack_floor)
    {
        return;
    }
    renderer.state = renderer.stack.back();
    renderer.stack.pop_back();
    free_unused_masks(renderer);
}

static void free_unused_masks(Renderer& renderer)
{
    int highest = renderer.state.clip_mask;
    for (const GraphicsState& saved : renderer.stack)
    {
        highest = saved.clip_mask > highest ? saved.clip_mask : highest;
    }
    renderer.masks.resize((size_t)(highest + 1));
}
