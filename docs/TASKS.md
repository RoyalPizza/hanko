# Tasks

One task at a time, in order. Tick it off and add anything learned under Notes before starting the
next. Milestones are described in `design.md`.

## Milestone 0: CLI

- [x] `build.bat`: debug and `release` builds, finds MSVC via vswhere if `cl` isn't on PATH,
      `/std:c++20 /W4 /WX /we4062`, output `bin\pdf.exe`, objects in `obj\`
- [x] `.gitattributes`: LF everywhere, CRLF for `.bat`
- [x] `compile_flags.txt` for clangd, in step with `build.bat`
- [x] `log` module: `log_info`, `log_warning`, `log_error` to stderr, `log_output` to stdout
- [x] `main`: dispatch on the command name (`switch` on an `enum class`), usage text, non-zero
      exit code on error
- [x] `file` module: read a whole file into a `std::vector<uint8_t>` (`_wfopen`, UTF-8 path)
- [x] `info` command, stub: reads the file, checks the `%PDF-` header, prints the version
- [x] Done check: `bin\pdf.exe info samples\<sample>.pdf` prints `PDF 1.7`

## Milestone 1: PDF read and write

### Read
- [ ] `pdf_lexer`: tokens (numbers, strings literal and hex, names with `#xx`, keywords,
      delimiters, comments). ISO 32000-1 §7.2
- [ ] `pdf_object`: object model (null, bool, int, real, string, name, array, dict, stream,
      reference). §7.3
- [ ] `pdf_parser`: parse objects and `n g obj ... endobj` from tokens
- [ ] Xref: `startxref`, classic xref table, trailer, `/Prev` chain. §7.5.4–7.5.6
- [ ] `pdf_document`: open, object lookup by number with cache, catalog
- [ ] Page tree: walk `/Pages`/`/Kids`, inherited attributes (`/MediaBox`, `/Rotate`,
      `/Resources`). §7.7.3
- [ ] `info` command, real: version, page count, page sizes and rotation
- [ ] `inflate`: zlib + Deflate decoder (stored, fixed, dynamic Huffman blocks, Adler-32).
      RFC 1950/1951. Tests against known zlib data
- [ ] `pdf_filter`: `FlateDecode` with PNG/TIFF predictors. §7.4
- [ ] `dump` command: one object, all objects, a page's annotations, a decoded stream
- [ ] Done check (read): `dump` of the sample matches what the Python findings script showed
      (`docs/sample-findings.md`)
- [ ] Xref streams and object streams (`/Type /XRef`, `/Type /ObjStm`). §7.5.7–7.5.8. Needed
      for files saved by newer writers; make a test file if no sample has them
- [ ] Broken-xref recovery: rebuild the object table by scanning for `obj` when xref is wrong

### Write
- [ ] `pdf_serialize`: write any object back as PDF syntax
- [ ] `deflate`: compressor (fixed Huffman is enough to start)
- [ ] `pdf_writer`: incremental update. Copy original bytes, append new/changed objects, new xref
      section (or xref stream if the original uses one), trailer with `/Prev`. §7.5.6
- [ ] `annotate` test command: append a simple square annotation with author and dates to a
      copy of a file
- [ ] Done check (write): the annotated copy opens in Foxit, the annotation shows with its author
      and date, the page is unchanged, and the original bytes are a prefix of the new file

## Milestone 2: Rasterize

- [ ] `bitmap` module: RGBA buffer, write BMP
- [ ] `render` command: page to BMP at a given zoom (white page first)
- [ ] `pdf_content`: content stream tokenizer and operator dispatch, graphics state stack
      (`q`/`Q`, `cm`). §8.2–8.4
- [ ] Page transform: `/MediaBox`, `/CropBox`, `/Rotate`, zoom → device pixels
- [ ] `raster`: anti-aliased path fill (non-zero and even-odd), rectangles first
- [ ] Paths: `m l c v y h re`, Bézier flattening. §8.5
- [ ] Colours: `g G rg RG k K`, DeviceGray/RGB/CMYK. §8.6
- [ ] Strokes: width, joins, caps, dashes, hairlines (minimum 1 pixel)
- [ ] Clipping: `W`/`W*`, clip masks. §8.5.4
- [ ] ExtGState: `gs` with the keys the samples use (`/CA`, `/ca`, `/LW`, ...)
- [ ] Done check (vector): sample table lines render correctly
- [ ] `font_truetype`: parse `cmap`, `loca`, `glyf`, `hmtx`, `head`; glyph outlines
- [ ] Text operators: `BT ET Tf Tm Td TD T* Tj TJ ' " Tc Tw Tz TL Ts`. §9.3–9.4
- [ ] Simple TrueType fonts with `/WinAnsiEncoding`, `/Widths`
- [ ] Type0 / `CIDFontType2` with `/Identity-H`, `/W` widths, `/CIDToGIDMap`. §9.7
- [ ] Non-embedded standard fonts: map Helvetica etc. to `C:\Windows\Fonts` (Arial ...)
- [ ] Form XObjects (`Do`), `/Matrix`, `/BBox`. §8.10
- [ ] Annotation appearance streams: draw `/AP /N` into `/Rect`. §12.5.5
- [ ] Done check: the sample page with all its markups renders correctly next to Foxit

## Milestone 3: Viewer GUI

- [ ] Vendor Dear ImGui (source) in `third-party/imgui/`, built at `/W0` as external
- [ ] Window, D3D11 device, main loop (ImGui Win32 + DX11 backends)
- [ ] Open file (dialog and command-line argument)
- [ ] Page as texture, scroll and pan
- [ ] Zoom: scaled old texture, then re-render
- [ ] Render only the visible area at high zoom
- [ ] Page navigation for multi-page files
- [ ] Done check: the sample opens and reads comfortably at any zoom

## Milestone 4+: Features

Each designed in `design.md` before it is built.

- [ ] Stamps: text and date markups (FreeText)
- [ ] Initials and signature: draw once, save the strokes, place as Ink
- [ ] Markup list: subject, page, author, dates
- [ ] Settings: author name, templates folder

## Notes

Things learned while doing the tasks above.

- M0: MSVC isn't on PATH here. `build.bat` finds it with vswhere and calls `vcvars64.bat`, which
  itself needs vswhere on PATH (else it prints "'vswhere.exe' is not recognized").
- M0: Run `build.bat` by full path or `.\build.bat` from PowerShell; `cmd /c build.bat` after
  `Set-Location` runs in the wrong folder.
- M0: Static CRT (`/MT`, `/MTd`) so `pdf.exe` runs without the VC++ redistributable.
- M0: `wmain` + UTF-8 conversion: non-ASCII paths work (tested with `tëst ü\prüfung.pdf`).
