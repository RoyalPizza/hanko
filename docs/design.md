# Design

Status: draft, 2026-12-08.

## Goal

**Hanko**: a personal Windows PDF editor for stamping PDFs: open a PDF, place stamps (initials, signature,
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
- **Dear ImGui** (git submodule, `third-party/imgui/`) with its Win32 + Direct3D 11 backends. The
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

- Command-line mode next to the GUI: `hanko-cli.exe dump file.pdf`, `hanko-cli.exe render file.pdf page
  out.bmp`, `hanko-cli.exe stamp ...`. Agents test through it, not the GUI.
- Decoders get plain `assert` tests against known inputs.
- Rendering is checked by eye against the same page in a normal PDF viewer.

## Plan

Milestones, in order. Each is finished before the next starts.

### Milestone 0: CLI

A command-line program to drive the PDF code during development and testing, before any GUI.

- `build.bat`, `src/` layout, logging module, `main` that dispatches on a command name.
- Commands are added as the PDF code grows: `info` (version, page count, sizes), `dump` (objects,
  annotations), `render` (page to BMP), later `stamp` etc.
- Done when: `hanko-cli.exe info samples\<file>.pdf` prints the page count.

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

One major feature at a time, each its own milestone, designed here before it is built.

### Milestone 4: Editor core

Agreed with the owner 2026-12-08. Markups (annotations) are their own layer on top of the page,
so each one can be hovered, selected, moved and deleted.

**Rendering:** page textures are rendered without annotations. Each annotation's appearance is
rendered into its own small texture (transparent background) at the current zoom and drawn on
top of its page. The rasterizer composites with alpha so a transparent bitmap stays transparent.

**Markups in a document:**
- *Existing*: the annotations in the file when it was opened. Read-only unless the toolbar
  toggle **Allow editing existing markups** is on (off by default, per document tab).
- *New*: placed since opening or the last save. Always editable.
- Editable markups can be moved (drag) and deleted (Delete key or context menu). Moving an
  existing markup shifts its `/Rect` and its geometry keys (`/InkList`, `/L`, `/Vertices`,
  `/QuadPoints`, `/CL`) and sets `/M` to now; its appearance stream is kept. Deleting an
  existing markup removes it from the page's `/Annots`.

**Mouse and keys in the page view:**
- Wheel: zoom, anchored at the cursor. Middle button drag: pan. Scrollbars, Page Up/Down,
  Home/End also scroll.
- Left click: select the markup under the cursor (Ctrl+click adds to the selection); click on
  empty page: clear the selection. Left drag on a selected editable markup: move it.
- Right click: context menu for the markup under the cursor (Delete, Properties).
- Delete: delete the selected editable markups. Escape: clear the selection.

**Saving:** File > Save (Ctrl+S) writes all changes of the tab (new, moved, deleted markups) as
one incremental update to the same file; File > Save As writes a new file. After saving, the
file is reopened from disk and the changes become existing markups.

**Tabs:** one tab per open document, each with its own view, markups, selection and toggle. A
tab with unsaved changes shows `*`; closing it (or the app) asks to save, discard or cancel.

**Properties:** a small window showing the selected markup's kind, subject, author, created and
modified dates, and text.

### Milestone 5: Tools and stamps

**Toolbar** (under the menu): Select, Text, Date, Line, Pen, the "Allow editing existing
markups" toggle, and zoom controls. Menus hold the same commands.
- *Text*: click on the page, type, Enter to finish (FreeText).
- *Date*: the Text tool with today's date already filled in; a shortcut, not a special kind.
- *Line*: drag for a straight line (Line annotation, §12.5.6.7).
- *Pen*: draw freehand (Ink annotation).

**Stamps:** a stamp is a saved group of one or more markups (text, ink, lines), placed together
with one click. Text in a stamp may contain `{date}`, `{time}` and `{author}`, filled in when
placed. Select markups, right click, **Save as stamp...**, give it a name.

**Stamps panel** on the right: each stamp's name and a small preview. The first nine have keys
1-9 (press the number, then click to place). Drag to reorder; the order decides the numbers.
Delete and rename from the context menu.

**Settings and stamps file:** `%APPDATA%\Hanko\hanko.ini` (author, date format) and
`%APPDATA%\Hanko\stamps.ini`. Tools > Settings changes the settings (menu only, not the
toolbar). The author defaults to the Windows user name; the date format to `M-D-YYYY`.

**Markup times:** `/CreationDate` is when a markup was placed; `/M` when it was last changed.
Both come from the system clock and can't be edited.

**How markups are written** (built and tested in M4 groundwork):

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

### Milestone 6: Windows integration

So Windows recognises the app, like the owner's invoice tool (`buisness-stuff/tools/invoice`):
- An icon (designed for Hanko: a seal stamp), in `assets/hanko.ico` with the usual sizes.
- `src/app.rc`: the icon (resource 1, also the window and taskbar icon), version info
  (product name Hanko, version, description, shown in Explorer's Properties), and the manifest.
- `src/app.manifest`: asInvoker (no UAC), Windows 10/11, PerMonitorV2 DPI, long paths, modern
  common controls.
- build.bat compiles it with `rc.exe` and links it into both executables (`/MANIFEST:NO`).

### Final milestone: Move to the hanko repo

The owner creates a GitHub repo `hanko` and clones it to `D:\royal-git\hanko`. The whole project
moves there, with its git history, and the executable becomes `hanko.exe`. Paths in CLAUDE.md
and the docs are updated to the new location.

### Milestone 7: Resize and cursors

Agreed with the owner 2026-12-08.

**Handles:** when every selected markup is editable, the selection's box gets small square
handles: one at each corner and, unless the selection holds text, one in the middle of each
edge. A single new line (Line tool) gets a handle at each end instead, so its ends can be
dragged.
- Corner handles scale uniformly about the opposite corner (the shape keeps its proportions).
- Edge handles stretch one way about the opposite edge.
- Several selected markups (e.g. a placed stamp) scale together, as one box.
- A box can't be made smaller than a few points.

**What scaling does:**
- *New text*: the font size scales; the box follows the text (owner's choice over wrapping
  text in a box; to be reviewed later).
- *New ink and lines*: the stroke points scale; the pen width stays.
- *Existing markups* (when editing is allowed): like a move, the change is written as a
  transform of `/Rect` and the geometry keys (`/InkList`, `/L`, `/Vertices`, `/QuadPoints`,
  `/CL`), and `/M` is set to now. The appearance stream is kept; viewers fit it to the new
  `/Rect` (ISO 32000-1 §12.5.5), so it stretches with the box.

**Cursors:** resize arrows over a handle (and while dragging it), the four-way move arrow over
a selected editable markup (and while moving), a hand while panning with the middle button.

**Hand tool** (owner, 2026-12-08): a toolbar and menu tool (key H) where a left drag pans, for
those who prefer it to the middle button. The cursor is a hand over the pages.

### Milestone 8: Snapshot stamps

Owner, 2026-12-08: the sample's sign-off table (Executed / Witnessed / Approved By) is a
Bluebeam Snapshot: one `/Subtype /Stamp` annotation whose appearance is a white rectangle plus
a copy of another page's drawing (vector lines, text, embedded fonts; no images). The owner needs
to place the same kind of thing, copied usually from a separate file they keep (a blank sign-off
sheet), sometimes from another page of the document being stamped.

Agreed with the owner 2026-12-08 (defaults proposed and accepted): a **white background**
(it covers what is under it, as in the sample), **only the page's own content** is copied
(markups inside the box are left out, so a signed table comes out blank), and a snapshot
stamp is **the snapshot alone** (no `{date}` fields; dates are placed as before). Vector copy
rather than an image: sharp at any zoom, real text, small files, and the renderer already
draws everything it needs.
- **Snapshot tool:** in any open tab, drag a box on a page. The page content inside the box
  becomes a new stamp (named like other stamps). The source is whatever file is open in that
  tab, so a separate sign-off file is opened in its own tab.
- **Stored:** each snapshot as a small PDF written by Hanko in `%APPDATA%\Hanko\snapshots\`,
  holding one form XObject (the page's content, clipped to the box, with the resources it uses:
  fonts, graphics states). `stamps.ini` refers to it by file name.
- **Placed:** one rubber stamp annotation (ISO 32000-1 §12.5.6.12), `/IT /StampSnapshot` (the
  stamp intent ISO 32000-2 defines), with the usual keys (`/T`, `/Subj`, `/CreationDate`, `/M`,
  `/NM`, `/F 4`, `/P`) and an `/AP /N` that draws the copied form. The copied objects are added
  to the incremental update with new object numbers.
- Moves, resizes (appearance stretches) and deletes like other markups.

### Milestone 9: Menus in the title bar

Owner, 2026-12-08: the standard title bar over a separate menu row wastes space. One top row
instead: the app icon, then the menus, then minimize, maximize and close on the right. No
"Hanko" text (the icon is enough).
- The standard title bar is removed (WM_NCCALCSIZE extends the client area over it); Windows
  still draws the shadow, rounded corners and resize borders.
- WM_NCHITTEST tells Windows what is where: empty parts of the row are the caption (drag,
  double-click to maximize, snap), the edges resize, our maximize button is HTMAXBUTTON so
  Windows 11 shows its snap layouts.
- Maximized, the row is kept below the part of the frame that sits off-screen.

### Maybe later: a pure Win32 branch

After the final milestone, the owner may try a branch with the GUI in plain Win32 (no Dear
ImGui), just to compare. Not planned work. Dear ImGui stays the main GUI (owner, 2026-12-08).

## Open questions

Answered with defaults (Settings can change them):

1. **Author name on markups:** the sample's markups all have author `<user-id>` (a Bluebeam user
   name). Should ours use a configured name that matches it?
2. **Markups for other people:** the sample has a colleague's initials and signature under the same
   author. Is one person placing both normal, or should each person's markups carry their own name?

Decided: the PDFs we stamp are mostly like the sample (checklists and forms
exported from Excel or Word). Build for that; scans, CAD drawings, and encryption only if such a
file turns up.
