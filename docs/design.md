# Design

Status: draft, 2026-12-08.

## Goal

**Bun**: a personal Windows PDF editor for stamping PDFs: open a PDF, place stamps (initials, signature,
date, custom text), and save. The stamped file is then uploaded (e.g. to M-Files) and reviewed in
whatever PDF viewer the reviewer uses.

Stamps are standard PDF annotations, so any viewer shows them. Not tied to any particular other
app. Measurement, OCR, and editing page content are out of scope.

## Requirements

1. **Standard PDF output.** Stamps are standard stamp annotations (ISO 32000-1). Any conforming
   viewer shows them, with author and dates.
2. **Honest timestamps.** Each stamp records the real time it was placed, from the system clock.
   No way to set or edit a stamp's date or author after the fact.
3. **Never damage the original.** Saving appends to the file (a PDF incremental update). The
   original bytes stay as they were, so existing annotations, form fields, and digital signatures
   keep working.
4. **Stamps stay annotations.** Not flattened into the page.

## How a stamp is stored

Rubber stamp annotation, ISO 32000-1 §12.5.6.12:

| Key | Value |
| --- | --- |
| `/Type /Annot`, `/Subtype /Stamp` | Rubber stamp annotation |
| `/Rect` | Position and size on the page, in PDF points |
| `/AP << /N ... >>` | Appearance stream: what the stamp looks like (text, signature image) |
| `/T` | Author |
| `/Subj` | Subject (e.g. "Checked", "Approved") |
| `/CreationDate`, `/M` | Created and last-modified time, PDF date format with UTC offset. Same value when placed |
| `/NM` | Unique annotation name |
| `/F 4` | Print flag, so the stamp prints |
| `/P` | Parent page |

The page's `/Annots` array gets a reference to the new annotation, written in the same
incremental update.

## Stamp templates

A template describes one kind of stamp. It is a hand-edited INI file in a templates folder next to
the executable:

- Name and Subject (e.g. "Checked").
- Size.
- A list of parts, each placed at a position inside the stamp: fixed text, a dynamic field
  (author name, date, date and time), or an image (a scanned signature or initials, PNG with
  transparency).
- Border and color.

Dynamic fields are filled from the system clock and the configured author name at the moment the
stamp is placed, then become fixed text in the appearance stream. `/CreationDate` uses the same
clock reading, so the text on the stamp and the metadata always agree.

## Program

Windows only. One Dear ImGui window:

- Page view: renders the current page, scroll and zoom.
- Stamp palette: list of templates with previews. Pick one, click on the page to place it.
- Stamp list: the stamps in the file with subject, page, author, and dates.
- Placed stamps that have not been saved yet can be moved or deleted. Deleting a saved stamp is a
  separate, deliberate action (also an incremental update).
- Save appends the incremental update to the same file. Save As writes the original bytes plus the
  update to a new file.

The author name comes from settings, defaulting to the Windows user's display name.

## Technical design

Follows `cpp/cpp.md` from dev-standards. Project-specific choices are in CLAUDE.md.

- **No third-party code except Dear ImGui.** Our own PDF parser, writer, and renderer, and every
  decoder they need (compression, fonts, images), written from the published specs.
- **Dear ImGui** (vendored source, `third-party/imgui/`) with its Win32 + Direct3D 11 backends. The
  main loop is explicit: poll messages, build the ImGui frame, render. Our renderer produces an
  RGBA bitmap per page, uploaded as a D3D11 texture and drawn with `ImGui::Image`. Stamps being
  placed are drawn over it with the ImGui draw list.
- **The renderer is a software rasterizer** on the CPU, drawing into a bitmap. No GDI, Direct2D, or
  DirectWrite for PDF content.

### Renderer scope

The renderer is the largest part of the project. It only has to show the PDFs we actually stamp
well enough to read them and place stamps accurately. Built in layers, each only as far as the
sample files need:

| Layer | Needed for | Size |
| --- | --- | --- |
| Parser: objects, xref tables and streams, object streams, broken-xref recovery | Everything | Medium |
| Flate (zlib inflate/deflate), ASCIIHex, ASCII85, LZW, RunLength, predictors | Everything | Small |
| Writer: incremental update | Stamping | Small |
| Encryption: RC4, AES, MD5, SHA-256 (files with no open password) | Only if files are encrypted | Medium |
| Content stream interpreter: graphics state, paths, transforms, clipping, colour spaces | Rendering | Medium |
| Rasterizer: anti-aliased fill (non-zero, even-odd), strokes (joins, caps, dashes), clipping, alpha | Rendering | Medium |
| Fonts: TrueType, CFF, Type 1, Type 3, CID fonts, encodings, standard 14 fallback | Text | Large |
| Images: Flate, JPEG, CCITT G4, JBIG2, JPEG 2000 | Scans, logos | Large |
| Transparency groups, soft masks, blend modes, shadings | Some files | Medium |

Non-embedded standard 14 fonts (Helvetica, Times, Courier, ...) are drawn from the matching Windows
font file (`C:\Windows\Fonts\arial.ttf` etc.) through our own TrueType parser.

### Modules (first cut)

| Module | Job |
| --- | --- |
| `main` | `WinMain`, window, D3D11 device, main loop |
| `ui` | ImGui panels: page view, stamp palette, stamp list |
| `texture` | Upload a page bitmap to a D3D11 texture, release it |
| `log` | Logging (per the standard) |
| `settings` | Author name, paths, hand-parsed INI |
| `pdf_lexer` | Tokens: numbers, strings, names, keywords, delimiters |
| `pdf_object` | Object model: null, bool, int, real, string, name, array, dict, stream, reference |
| `pdf_document` | Open a file: xref, trailer, object lookup and cache, page tree, decryption |
| `pdf_filter` | Stream decoders (Flate, ASCII85, LZW, ...) and predictors |
| `inflate` / `deflate` | zlib compression |
| `pdf_writer` | Incremental update: new objects, xref section or xref stream, trailer with `/Prev` |
| `pdf_content` | Content stream interpreter: operators to drawing calls |
| `raster` | Path filling and stroking into an RGBA bitmap, clipping |
| `font_truetype`, `font_cff`, `font_type1` | Font parsing and glyph outlines |
| `image_jpeg`, `image_ccitt`, `image_png`, ... | Image decoders (PNG for signature images) |
| `view` | Scroll, zoom, page-to-screen coordinate mapping |
| `stamp_template` | Load stamp templates |
| `stamp` | A placed stamp: template, page, rectangle, timestamp, author |

### Testing

- Command-line mode next to the GUI: `pdf.exe dump file.pdf`, `pdf.exe render file.pdf page
  out.bmp`, `pdf.exe stamp ...`. Agents test through it, not the GUI.
- Decoders get plain `assert` tests against known inputs.
- Rendering is checked by eye against the same page in a normal PDF viewer.

## Plan

Milestones, in order. Each is finished before the next starts.

### Milestone 0: CLI

A command-line program to drive the PDF code during development and testing, before any GUI.

- `build.bat`, `src/` layout, logging module, `main` that dispatches on a command name.
- Commands are added as the PDF code grows: `info` (version, page count, sizes), `dump` (objects,
  annotations), `render` (page to BMP), later `stamp` etc.
- Done when: `pdf.exe info samples\<file>.pdf` prints the page count.

### Milestone 1: PDF read and write

Decode and edit PDFs, driven and tested through the CLI. No rendering.

- **Decode:** lexer, objects, xref tables and streams, object streams, Flate (inflate) and the
  other filters the samples use, page tree, broken-xref recovery.
- **Edit:** incremental update writer. Add objects, change a page's `/Annots`, append xref and
  trailer.
- CLI: `info`, `dump`, and a test edit command (e.g. add a simple annotation to a copy).
- Done when: every sample decodes fully with `dump`, and a test edit opens cleanly in another PDF
  viewer with the original content unchanged.

### Milestone 2: Rasterize

Render pages to images, driven and tested through the CLI.

- Content stream interpreter, rasterizer (anti-aliased fills, strokes, clipping), TrueType fonts,
  page `/Rotate`, annotation appearance streams.
- CLI: `render` a page to BMP at a given zoom.
- Order follows the sample files: what they use first, nothing they don't use.
- Done when: every sample, with its markups, renders correctly, checked by eye against another
  viewer.

### Milestone 3: Viewer GUI

Dear ImGui window for opening and viewing. Very simple, no editing.

- Open a file, show pages, scroll, pan, zoom (re-render on zoom, render the visible area).
- Done when: the samples can be opened and read comfortably.

### Milestone 4+: Features

One major feature at a time, each its own milestone: stamps (text, date, initials/signature
ink), markup list, and whatever comes next. Each feature is designed in this doc before it is
built.

### Milestone 4: Stamps

What the sample showed (`sample-findings.md`): dates and values are text markups (FreeText),
initials and signatures are pen strokes (Ink). So "stamps" here are those two kinds.

**Markups written** (standard keys only, any viewer shows them):

| Kind | `/Subtype` | Content | Appearance |
| --- | --- | --- | --- |
| Text, date | `FreeText` | `/Contents` text, `/DA` font and colour | Helvetica text, one line |
| Initials, signature | `Ink` | `/InkList` strokes in page coordinates | Round-capped strokes |

Every markup gets `/T` (author), `/Subj` (template name), `/CreationDate` and `/M`, `/NM`,
`/F 4` (print), `/P`, `/C` (colour) and an `/AP /N` appearance stream. `/CreationDate` is the
moment the markup was placed. `/M` is the same, or the time it was last moved before saving.

**Rotated pages:** markups are placed where the user clicks on the screen and must read
upright. Screen positions go through the inverse of the page-to-pixel matrix into page space.
A text appearance gets `/Matrix` = rotation by the page's `/Rotate` (counter-clockwise), so it
is upright on screen; its `/Rect` is the box that results. Ink strokes are converted point by
point, so they need no matrix.

**Templates:** `pdf-stamps.ini` next to the exe, hand-parsed INI, one `[stamp]` section each:

```
[stamp]
name = Date
kind = text          ; text or ink
text = {date}        ; {date}, {time} and {author} are filled in when placed
size = 8             ; font size in points (text); height in points (ink)
color = 0255D6

[stamp]
name = My Initials
kind = ink
size = 30
color = 0000FF
width = 1.5          ; line width in points
stroke = 0.1 0.2 0.15 0.25 ...   ; one line per stroke, x y pairs, 0..1 of the box height
```

Default templates when the file doesn't exist: Date, Text (asks for the text), Check mark.
Initials and signatures are drawn in the app (Stamps > Draw New...) with the mouse or a pen,
then saved as a template.

**Settings:** `pdf.ini` next to the exe: `author` (default: the Windows user name) and
`date_format` (default `M-D-YYYY`, like the sample's `12-8-2026`). Edit > Settings changes them.

**In the viewer:**
- Stamp palette on the left: the templates. Pick one, click on a page to place it.
- Placed markups stay pending until saved: drawn over the page, can be dragged to move or
  deleted with Delete. File > Save (Ctrl+S) writes them all as one incremental update to the same
  file; File > Save As writes a copy. After saving, the file is reopened from disk.
- Closing or opening another file with unsaved markups asks first.
- Markup list (View > Markups): every markup in the file plus pending ones: page, kind, subject,
  author, created, modified. Clicking one goes to its page.
- Deleting saved markups is not part of this milestone.

**Code:** shared modules `ini`, `settings`, `stamp_template`, `markup` (builds the annotation
objects and appearance streams, adds them to an update), so the CLI can test writing:
`pdf stamp <in> <out> <page> <x> <y> <template name> [text]`. GUI module `stamp_tools` for the
palette, pending markups, drawing and the markup list.

Defaults chosen without the owner (open questions 1 and 2 below): the author is one name from
Settings, used for every markup, the Windows user name until changed; a markup placed "for"
someone else (e.g. a colleague's initials) still carries the person who placed it, because `/T` is who
made the markup.

### Final milestone: Move to the bun repo

The owner creates a GitHub repo `bun` and clones it to `D:\royal-git\bun`. The whole project
moves there, with its git history, and the executable becomes `bun.exe`. Paths in CLAUDE.md
and the docs are updated to the new location.

## Open questions

For Milestone 4 (stamps), not needed before then:

1. **Author name on markups:** the sample's markups all have author `<user-id>` (a Bluebeam user
   name). Should ours use a configured name that matches it?
2. **Markups for other people:** the sample has a colleague's initials and signature under the same
   author. Is one person placing both normal, or should each person's markups carry their own name?

Decided: the PDFs we stamp are mostly like the sample (checklists and forms
exported from Excel or Word). Build for that; scans, CAD drawings, and encryption only if such a
file turns up.
