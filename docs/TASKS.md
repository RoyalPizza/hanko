# Tasks

One task at a time, in order. Tick it off and add anything learned under Notes before starting the
next. Milestones are described in `design.md`.

## Milestone 0: CLI

- [x] `build.bat`: debug and `release` builds, finds MSVC via vswhere if `cl` isn't on PATH,
      `/std:c++20 /W4 /WX /we4062`, output `bin\hanko-cli.exe`, objects in `obj\`
- [x] `.gitattributes`: LF everywhere, CRLF for `.bat`
- [x] `compile_flags.txt` for clangd, in step with `build.bat`
- [x] `log` module: `log_info`, `log_warning`, `log_error` to stderr, `log_output` to stdout
- [x] `main`: dispatch on the command name (`switch` on an `enum class`), usage text, non-zero
      exit code on error
- [x] `file` module: read a whole file into a `std::vector<uint8_t>` (`_wfopen`, UTF-8 path)
- [x] `info` command, stub: reads the file, checks the `%PDF-` header, prints the version
- [x] Done check: `bin\hanko-cli.exe info samples\<sample>.pdf` prints `PDF 1.7`

## Milestone 1: PDF read and write

### Read
- [x] `pdf_lexer`: tokens (numbers, strings literal and hex, names with `#xx`, keywords,
      delimiters, comments). ISO 32000-1 §7.2
- [x] `pdf_object`: object model (null, bool, int, real, string, name, array, dict, stream,
      reference). §7.3
- [x] `pdf_parser`: parse objects and `n g obj ... endobj` from tokens
- [x] Xref: `startxref`, classic xref table, trailer, `/Prev` chain. §7.5.4–7.5.6
- [x] `pdf_document`: open, object lookup by number with cache, catalog
- [x] Page tree: walk `/Pages`/`/Kids`, inherited attributes (`/MediaBox`, `/Rotate`,
      `/Resources`). §7.7.3
- [x] `info` command, real: version, page count, page sizes and rotation
- [x] `inflate`: zlib + Deflate decoder (stored, fixed, dynamic Huffman blocks, Adler-32).
      RFC 1950/1951. Tests against known zlib data
- [x] `pdf_filter`: `FlateDecode` with PNG/TIFF predictors. §7.4
- [x] `dump` command: one object, all objects, a page's annotations, a decoded stream
- [x] Done check (read): `dump` of the sample matches what the Python findings script showed
      (`docs/sample-findings.md`)
- [x] Xref streams and object streams (`/Type /XRef`, `/Type /ObjStm`). §7.5.7–7.5.8. Needed
      for files saved by newer writers; make a test file if no sample has them
- [x] Broken-xref recovery: rebuild the object table by scanning for `obj` when xref is wrong

### Write
- [x] `pdf_serialize`: write any object back as PDF syntax
- [x] `deflate`: compressor (fixed Huffman is enough to start)
- [x] `pdf_writer`: incremental update. Copy original bytes, append new/changed objects, new xref
      section (or xref stream if the original uses one), trailer with `/Prev`. §7.5.6
- [x] `annotate` test command: append a simple square annotation with author and dates to a
      copy of a file
- [ ] Done check (write): the annotated copy opens in Foxit, the annotation shows with its author
      and date, the page is unchanged, and the original bytes are a prefix of the new file

## Milestone 2: Rasterize

- [x] `bitmap` module: RGBA buffer, write BMP
- [x] `render` command: page to BMP at a given zoom (white page first)
- [x] `pdf_content`: content stream tokenizer and operator dispatch, graphics state stack
      (`q`/`Q`, `cm`). §8.2–8.4
- [x] Page transform: `/MediaBox`, `/CropBox`, `/Rotate`, zoom → device pixels
- [x] `raster`: anti-aliased path fill (non-zero and even-odd), rectangles first
- [x] Paths: `m l c v y h re`, Bézier flattening. §8.5
- [x] Colours: `g G rg RG k K`, DeviceGray/RGB/CMYK. §8.6
- [x] Strokes: width, joins, caps, dashes, hairlines (minimum 1 pixel)
- [x] Clipping: `W`/`W*`, clip masks. §8.5.4
- [x] ExtGState: `gs` with the keys the samples use (`/CA`, `/ca`, `/LW`, ...)
- [x] Done check (vector): sample table lines render correctly
- [x] `font_truetype`: parse `cmap`, `loca`, `glyf`, `hmtx`, `head`; glyph outlines
- [x] Text operators: `BT ET Tf Tm Td TD T* Tj TJ ' " Tc Tw Tz TL Ts`. §9.3–9.4
- [x] Simple TrueType fonts with `/WinAnsiEncoding`, `/Widths`
- [x] Type0 / `CIDFontType2` with `/Identity-H`, `/W` widths, `/CIDToGIDMap`. §9.7
- [x] Non-embedded standard fonts: map Helvetica etc. to `C:\Windows\Fonts` (Arial ...)
- [x] Form XObjects (`Do`), `/Matrix`, `/BBox`. §8.10
- [x] Annotation appearance streams: draw `/AP /N` into `/Rect`. §12.5.5
- [ ] Done check: the sample page with all its markups renders correctly next to Foxit
      (looks right to me; the owner still has to compare it with Foxit)

## Milestone 3: Viewer GUI

- [x] Dear ImGui in `third-party/imgui/` (now a git submodule at v1.93.1), built at `/W0` as
      external
- [x] Window, D3D11 device, main loop (ImGui Win32 + DX11 backends)
- [x] Open file (dialog and command-line argument)
- [x] Page as texture, scroll and pan
- [x] Zoom: scaled old texture, then re-render
- [x] Render only the visible area at high zoom
- [x] Page navigation for multi-page files
- [x] Done check: the sample opens and reads comfortably at any zoom

## Milestone 4: Editor core

- [x] Groundwork: `ini`, `settings`, `stamp_template`, `markup` (FreeText/Ink writer with
      appearance streams, upright on rotated pages), `pdf stamp` CLI command
- [x] Tests for the groundwork (ini, templates, dates, markup write and read back)
- [x] Rasterizer composites with alpha (transparent bitmaps)
- [x] Render one annotation's appearance into its own bitmap; pages render without annotations
- [x] Viewer: annotation layer (one texture per annotation), hit testing
- [x] Mouse: wheel zoom at cursor, middle-drag pan, left click select, Ctrl+click add
- [x] Editor model per document: existing vs new markups, selection, read-only toggle
- [x] Move (drag) and delete editable markups; context menu; Delete and Escape keys
- [x] Writer: moved existing markups (Rect + geometry + /M) and deleted ones (/Annots)
- [x] Save (Ctrl+S) and Save As; reopen after saving
- [x] Tabs: several documents, unsaved marker, ask before closing
- [x] Properties window for the selected markup
- [x] Done check: open the sample, toggle editing, move a markup, delete one, place nothing
      else, save to a copy, reopen: the changes are there and the rest is untouched
- [x] Redraw only when something happens (sleep in WaitMessage after a few idle frames)

## Milestone 5: Tools and stamps

- [x] Toolbar: Select, Text, Date, Line, Pen, editing toggle, zoom
- [x] Text tool (type on the page), Date tool (text prefilled with today's date)
- [x] Line tool (Line annotation) and Pen tool (freehand Ink)
- [x] Stamps as groups of markups; Save as stamp from a selection
- [x] Stamps panel: name, preview, keys 1-9 by order, drag to reorder, rename, delete
- [x] Settings and stamps in `%APPDATA%\Hanko\`; Edit > Settings

## Milestone 6: Windows integration

- [x] Icon (`assets/hanko.ico`), resource script with icon, version info and manifest
- [x] build.bat: rc.exe, link into both executables; window and taskbar icon

## Final milestone: Move to the hanko repo

- [x] Owner creates the GitHub repo `hanko` and clones it to `D:\royal-git\hanko`
- [x] Move the project there, keeping git history
- [x] Rename the executable to `hanko.exe` (build.bat, usage text, docs)
- [x] Update paths in CLAUDE.md and docs; build and `test` pass in the new location

## Milestone 7: Resize and cursors

- [x] Writer: existing markups scaled (transform of /Rect and geometry keys, /M), with tests
- [x] `markup_scale` for new markups (text font size, stroke points), with tests
- [x] Handles on the selection; drag to resize (corners uniform, edges stretch, line ends)
- [x] Cursors: resize arrows on handles, move arrow on selected markups, hand while panning
- [x] GUI test option `--test-resize`; checked with the CLI
- [ ] Owner: check a resized copy in Foxit, and the cursors
- [ ] Owner review (later): text resizes by font size. Keep it, or switch to a text box that
      wraps its text (like Foxit's Text Box)?

## Milestone 8: Snapshot stamps

- [x] Design agreed (white background, page content only, snapshot alone)
- [x] Capture: page content clipped to a box -> a small snapshot PDF (deep copy of resources)
- [x] Writer for a new PDF file (not an update), for snapshot files
- [x] Place: /Subtype /Stamp with /AP drawing the copied form, objects copied into the update
- [x] Stamps hold snapshot markups (stamps.ini + %APPDATA%\Hanko\snapshots\); previews
- [x] Snapshot tool (S): drag a box, name the new stamp; draw, move, resize, delete like others
- [x] Tests (capture, place, render), CLI `snapshot`, GUI `--test-snapshot`
- [ ] Owner: check a placed snapshot in Foxit

## Milestone 9: Menus in the title bar

- [x] No standard title bar (WM_NCCALCSIZE); icon, menus and window buttons in one ImGui row
- [x] WM_NCHITTEST: caption, resize edges, window buttons (snap layouts on maximize)
- [x] Maximized; screenshots; hit tests checked on the live window
- [ ] Owner: try dragging, snapping, maximize hover (snap layouts), double-click, Alt+Space

## Stress test round (owner, 2026-12-08)

The owner asked for a few hours of testing everything: stability, leaks, performance, common
PDF features. Done with three agents (real-world corpus, fuzzing with AddressSanitizer, GUI
end to end) and a soak mode.

- [x] GUI `--test-soak seconds`: zoom, scroll, place/delete, reopen in a loop; memory and
      handles watched from outside
- [x] Images (§8.9): XObjects and inline images, colour spaces, /Decode, image masks, soft
      masks, explicit and colour-key masks; drawn through the CTM, averaged down when shrunk
- [x] JPEG decoder (DCTDecode): baseline, extended, progressive; restart markers; chroma
      upsampling
- [x] Filters: ASCIIHex, ASCII85, LZW (with predictors), RunLength
- [x] GUI agent fixes: non-finite coordinates refused; very big markups drawn at a reduced
      resolution; test options don't swallow the next option; lexer integer overflow
- [x] Fonts drawn with a substitute find characters through /ToUnicode (Type 1 built-in
      encodings no longer draw symbols; CID fonts without TrueType are drawn, not dropped)
- [x] Fuzz findings (ASan agent): no memory-safety bugs in ~94k fuzz cases / 350k runs; 3 stack
      overflows, 1 unreadable stamp, 10 hangs/memory bombs from crafted files, all fixed
- [ ] Owner: look at images in real files (logos, scans)

## Small: tab names

- [x] Shorten long tab names so more tabs fit; full file name in a
      tooltip when hovering the tab

## Small: signature pad (owner, 2026-12-09)

- [x] "New signature..." in the stamps panel and the Tools menu: a pad to sign on with the
      mouse or a pen (toolbar colour and width), Clear, a name, Save as stamp. Saved as one
      ink stamp and picked right away. `stamp_from_strokes`, `--test-signature`
- [ ] Owner: sign on the pad, place the stamp, check it in Foxit

## Themes (branch ui-clean, owner, 2026-12-09)

- [x] Concepts for a cleaner UI (Daylight, Graphite, Washi) and fun ones (Sakura, Matsuri,
      Treasure Map, Neon Tokyo); screenshots in docs/ui-concepts
- [x] Owner kept Graphite (default), Daylight, Washi and Matsuri, plus Classic (the old look)
- [x] Theme in Settings, previewed live, Cancel goes back; saved as `theme = <key>` in
      hanko.ini; `--theme key` for one run, `--test-settings` to screenshot the dialog
- [x] Owner feedback: Matsuri stamps title just "Stamps"; 3 px above the menus; Matsuri tabs
      lighter so they stand out; "Edit existing" checkbox (with a tooltip) instead of the
      lock button; Edit > Properties greyed out with nothing selected
- [x] No letter keys for the tools; 1-9 for stamps and Ctrl+O / Ctrl+S stay (owner)
- [x] Toolbar buttons centred in the row (6 px above and below; it was 6 and 18), a divider
      after the tools (before colour and sizes)
- [x] Stamps panel folds to a strip (chevron in its header; the strip shows the stamp icon
      and "Stamps" written downward, and unfolds on a click anywhere), remembered as
      `stamps_panel = open|collapsed` in hanko.ini; `--test-collapse` for screenshots
- [x] Right click on a tab: Close, Close Others, Close All. Several tabs close one at a time,
      so each unsaved one is asked about; Cancel stops the rest. The command line opens every
      file given; `--test-close-others`, `--test-close-all`
- [x] A ⌄ button at the right end of the tab row lists every open file (ImGui's own list
      button only goes on the left; the tab row is narrowed for it through WorkRect);
      `--test-tab-list`
- [x] Pan cursor: our own open hand, a fist while dragging (Font Awesome hand and
      hand-back-fist, white with a dark edge), instead of Windows' pointing finger;
      `--test-hand x y grab`
- [x] Merged into main; released as v0.11.0
- [x] Matsuri is the default theme (owner likes it most); first in the Settings list
- [x] Zoom keys: only Ctrl+= / Ctrl+- (Ctrl+0/1/2 removed, owner)
- [x] CLI `save-stamp <file> <page> <name> <annotation numbers...>`: markups from a file become
      a stamp in the stamps file (as Save as stamp does); same name replaces
- [x] FreeText colour read from /DS (CSS color:#RRGGBB) over /DA: Bluebeam writes black in /DA
- [x] No Date stamp by default (the Date tool does it); removed from the owner's stamps too
- [x] Date tool shows today's date as a ghost under the mouse (texture from markup_draw, so it
      is exactly what gets placed); `--test-date-ghost x y`
- [x] Colour: a swatch that opens 8 basic colours (Blue, Black, Red, Green, Orange, Purple,
      Teal, Grey) instead of the full picker; `--test-colors`
- [x] Typing new text shows it as it will be placed: Arial loaded in ImGui at the text size
      times the zoom (ImGui sizes fonts by ascent+descent, so the size is scaled by a ratio
      measured once against the PDF font), the toolbar colour, on the placed text's baseline,
      no field background, a thin outline. Size and colour apply while typing.
      `--test-typing x y text`
- [x] Saving a stamp under an existing name replaces it in place (same position and key);
      Save as stamp and the signature pad say so and show Replace. Placed stamps are copies
      and never change. stamps_find / stamps_put; `--test-stamp-dialog name`
- [x] Escape goes back to Select from every tool, also while typing text (the text is dropped,
      never placed, even if the field had lost the keyboard); `--test-escape`
- [x] Windows identity: the viewer's file description is "Hanko" (Task Manager, Open with);
      its own taskbar app id "RoyalPizza.Hanko" (SetCurrentProcessExplicitAppUserModelID), so
      pins don't depend on the exe's path; company name "RoyalPizza" in the version info. Not done yet (owner's choice): registering for
      "Open with" / default PDF app.
- [x] One Hanko at a time: a launch with only files (Open with, double-click) hands them,
      made absolute, to the running Hanko (mutex + a window property on the first window,
      WM_COPYDATA), which opens them as tabs and comes to the front. Launches with test
      options always run on their own. Dropping several files opens all of them.
      `--test-frames n` waits longer before a screenshot.
- [x] Add Blank Page (Edit menu, and right click on a page away from markups): after the
      page, same size, crop box and rotation; an unsaved change (in memory, markups on later
      pages move along), written on save as a new page object in its parent's /Kids with
      /Count raised up the tree (src/pdf/pdf_pages.*). CLI `add-page`; tests cover a
      nested tree, inherited /Rotate, a markup on the new page and the original bytes;
      `--test-add-page n`. Snapshots refuse an unsaved blank page.
- [x] Dragging a stamp to reorder scrolls the panel near its top or bottom edge (faster closer
      to the edge; frames keep coming while it scrolls); `--test-drag x0 y0 x1 y1`
- [x] Fixed: jpeg.cpp and inflate.cpp both had a `struct BitReader`; the linker kept one
      implicit constructor for both, so the JPEG decoder ran inflate's and overflowed its stack
      variable (found by the ASan build; debug builds could corrupt the stack). Renamed to
      JpegBitReader / InflateBitReader; no other struct or enum name repeats across src/.
- [x] The viewer's log is in %APPDATA%\Hanko (the exe's folder may need admin, e.g. Program
      Files): hanko.log, the run before kept as hanko.previous.log, test runs in
      hanko-test.log; timestamped lines, 10 MB cap. Logged: start (version, command line,
      folders, monitor scale, theme, stamps), files opened (size, pages, markups, xref, time),
      saves (what changed, bytes appended), blank pages, stamps placed, tabs closed,
      settings and stamps saved, exit, and a crash line (exception code, offset in the exe).
      Fixed on the way: the typing font was loaded again on every theme change.
- [x] Add Blank Page check on 166 public PDFs + 19 built trees (agent): all real files pass.
      Fixed what it found in broken trees: counts are now set along the path the tree was read
      by (page ancestors recorded), each node's /Count = the pages under it (not old + added),
      so wrong or missing /Parent or /Count, or a root whose /Parent is the catalog, no longer
      put counts in the wrong place; /UserUnit is copied; files whose page tree was only
      partly read (too deep, a node seen twice) are refused for adding pages.
- [x] Stamp Properties (right click a stamp): name, an optional Author (empty: Settings'),
      what it holds, its size. A stamp's author is written into each copy placed from it;
      replacing a stamp keeps it. CLAUDE.md's rule now allows this (owner, 2026-12-09):
      the author of a placed markup is still never edited. `--test-stamp-properties n`
- [x] Stamp import/export (branch next): File > Export Stamps (tick which) writes one
      .hanko-stamps file (the stamps file's INI with a [hanko] header, snapshots' PDFs inside
      as hex, authors kept); File > Import Stamps or dropping the file lists its stamps, and
      a taken name can Replace (default), Keep both ("Name (2)") or Skip. CLI export-stamps,
      import-stamps; `--test-export`, `--test-import file`
- [x] Save as stamp only mentions {date} when the selection's text has today's date in it
- [x] Stamp previews sit on a cream paper card (owner's pick of 6 concepts, not white), in
      every theme, so any ink reads on dark panels. The card is part of the entry (clickable,
      no overlap). Concepts kept in docs/ui-concepts/stamp-previews.png, stamp-panel-tint.png.
- [x] Undo / redo (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z, Edit menu), per tab, up to 100 steps:
      a snapshot of the unsaved state (markups without textures, added blank pages, dirty)
      before each change. One step per action: a placed stamp (all its markups), a whole
      drag, a whole resize, a delete, a blank page. Cleared on open and save (a save is in the
      file). A text field being typed in keeps Ctrl+Z for its text. `--test-undo n`,
      `--test-redo n`; checked through saved files (counts, pages, positions).
- [x] Undo stress test, `--test-undo-stress gestures out.pdf` (src/gui/undo_stress.cpp):
      random placements, pages, deletes, real mouse drags, clicks, handle drags and clicks,
      Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z bursts, undo in the middle of a drag, zooms; after every
      frame the tab is compared with a model of the history (states and both lengths). Found
      and fixed: a click on a resize handle, or a resize that changed nothing (held at the
      smallest size), added an empty step and dropped the redo history. A resize is now
      recorded from its first frame that changes a markup.
- [x] Recent files, listed in the File menu itself (owner: no Open Recent submenu): the last 7
      files opened (or saved with Save As), newest first, in %APPDATA%\Hanko\recent.ini
      (`[recent]`, `file = path` lines; src/recent.cpp). Reopening a listed file moves it to
      the top (paths compared ignoring case and slash style). The list is read again before
      each change, so two windows don't lose each other's files. Files no longer there are
      dropped at startup and each time the File menu opens (and, with a message, if one goes
      between). Test runs leave it alone unless `--test-recent`; `--test-open-recent n` picks
      the nth. CLI test `recent:` checks.
- [ ] Owner: try the themes on real files
- [ ] Owner: grab more work samples, especially ones where someone pasted a screenshot or image
      (e.g. a signature table pasted in). Reported 2026-12-10: a snapshot over such an image
      didn't take it. Likely cause: Snapshot copies only the page's own content, not markups
      (annotations) on top of it, and Save as stamp only takes text, lines and ink. So an image
      pasted as a markup can't be snapshotted or turned into a stamp, whole or in part. With a
      sample: see how it is stored (a markup, or in the page), then decide whether Snapshot
      should include the markups in its box, and whether Save as stamp should take any markup
      by its appearance.

## Notes

Things learned while doing the tasks above.

- M0: MSVC isn't on PATH here. `build.bat` finds it with vswhere and calls `vcvars64.bat`, which
  itself needs vswhere on PATH (else it prints "'vswhere.exe' is not recognized").
- M0: Run `build.bat` by full path or `.\build.bat` from PowerShell; `cmd /c build.bat` after
  `Set-Location` runs in the wrong folder.
- M0: Static CRT (`/MT`, `/MTd`) so `hanko-cli.exe` runs without the VC++ redistributable.
- M0: `wmain` + UTF-8 conversion: non-ASCII paths work (tested with `tëst ü\prüfung.pdf`).

- M1: Test command `pdf test`: 75 checks (zlib vectors for all three block types, deflate round
  trips, lexer, parser, serializer, PNG predictor, in-memory PDFs with an xref table, with an xref
  stream + object stream, with a broken xref, and incremental updates of both kinds).
- M1: Every stream in the sample (117) decodes byte-identical to Python's zlib.
- M1: The sample uses a classic xref table, no object streams. Xref/object stream support is only
  tested on the in-memory test files.
- M1: Writer refuses files whose xref had to be rebuilt (their `/Prev` chain is broken) and
  encrypted files. Revisit if a real file needs it.
- M1: Python on Windows prints `\r\n`; strip `\r` when comparing its output in bash.
- M1: `.clang-format` added (standard's formatting); run `clang-format -i` on `src/` after edits.
- M1 review fixes: hybrid files (table free entries replaced by /XRefStm), unique temp file for
  saving (GetTempFileNameW, deleted on failure), allocation caps (object numbers <= file size,
  predictor rows <= data, cache is a map), a few bad xref offsets are fixed by scanning instead
  of a full rebuild, `annotate` always gives the page its own inline /Annots (indirect arrays may
  be shared between pages) and refuses if /Annots can't be read, reals keep 15 significant
  digits, `info` prints the version even when opening fails, `dump ... stream` checks writes.
- M1 review: identifiers renamed to the standard's no-abbreviation rule (number, generation,
  object, document, dictionary, reference, parameters, annotation, position, arguments).
- M1: Foxit visual check of `annotate` output still waiting for the owner.
- M2: `pdf render <file> <page> <out.bmp> [dpi] [--no-annotations]`. The sample renders with
  its table, Calibri text, and all 103 markups (FreeText, ink, snapshot stamp). Release build:
  ~40 ms at 96 dpi including markups; the debug build is ~10x slower.
- M2: Rules thinner than a pixel (filled rects and strokes) are drawn 1 pixel wide, like viewers
  that "enhance thin lines"; the sample's 0.06 pt table lines would be invisible otherwise.
- M2: Not drawn yet (warn once): images, shadings, patterns, Type 1 / CFF font programs
  (substituted by a Windows font), Type 3 glyphs, transparency groups and soft masks.
- M2: Encoding tables in `src/font/font_encoding.cpp` were generated once from cp1252 and the
  Annex D glyph names.
- M2: Bug found while testing: `Tf` was ignored because the operand check wanted both operands
  to be numbers. Mixed-type operands need their own checks.
- M2 review fixes: forms can't pop their caller's graphics states (stack floor), clip masks
  cover only their area and are freed on Q, DeviceN up to 32 components, Indexed hival clamped,
  render size limits (200 M pixels for `render`, int-safe page sizes, BMP < 4 GB), thin strokes
  under non-uniform transforms drawn 1 px in device space, bounds checks in composite glyphs,
  odd dash arrays repeat (`[3]` = 3 on 3 off), Type 3 fonts skipped with FontMatrix widths, no
  Mac-cmap guessing for substitute fonts, `render` timing with C `clock()` (no Windows timing
  APIs outside the allowed uses).
- M3: Two executables: `hanko-cli.exe` (CLI) and `hanko.exe` (viewer, /SUBSYSTEM:WINDOWS). Shared code
  compiles once; ImGui compiles at /W0 with /external:I.
- M3: GUI test hook: `--screenshot out.bmp` (with `--zoom`, `--page`) saves the back buffer and
  exits; checked at fit width, 40%, 500% (partial rendering), and a 3-page file with a rotated
  page at 30% and page 2.
- M3: Page textures: whole page if it fits 4096 x 4096, else the visible part plus up to half a
  view on each side (always containing the visible part). After a zoom, one page re-renders per
  frame; the others show their old texture scaled until their turn.
- M3: `far` is a Windows macro (windef.h); don't use it as a name.
- M3 review fixes: 4096 window centred on the visible part (wide windows re-rendered every
  frame), no panning from the scrollbars, failed textures aren't retried every frame, long log
  messages aren't cut at 4 KB, build.bat scans src recursively and fails on duplicate file names,
  zero-size pages don't produce NaN scroll, per-monitor DPI (WM_DPICHANGED, GetDpiForWindow),
  Ctrl+wheel zooms one step per whole wheel notch (touchpads).
- Owner 2026-12-08: simple `#define` constants are fine (dev-standards cpp.md updated,
  uncommitted there). Used for the AppData folder name, where it joins string literals.
- M4: Pages render without annotations; every markup is its own transparent texture on top,
  re-rendered on zoom (up to 64 per frame). Hit testing uses the markup's /Rect.
- M4: Mouse: wheel zooms at the cursor, middle button pans, left click selects (Ctrl adds),
  left drag moves editable selected markups, right click opens the context menu.
- M4: GUI test options: `--allow-editing --select n --test-move dx dy --test-delete
  --save-as out.pdf --screenshot out.bmp`. Checked: move on the rotated sample page shifts
  /Rect by +40 on page y, sets /M, keeps /CreationDate and the original bytes; delete drops
  the /Annots entry.
- M4: Text markups, lines and stamps are placed in M5; M4 edits markups already in a file.
- M4 review fixes: links/form fields/popups drawn again (in the layer, not selectable), markup
  textures keyed by render DPI (monitor changes), closing tabs keeps the right tab selected and
  never erases during the tab loop, moves start past the drag threshold (a click only selects),
  only the selected tab counts as busy, Save As onto a file open in another tab is refused,
  no Ctrl+O behind a dialog, tabs show only the `*` (no ImGui dot).
- M5: A stamp is a name plus markups (text, ink, line) stored relative to the group's top-left
  corner in `stamps.ini` ([stamp] then its [markup] sections). Text may hold {date}, {time},
  {author}; Save as stamp turns today's date back into {date}. Placing centres the group on the
  click and selects all of it, so it moves as one.
- M5: New markups live in the tab (EditorMarkup.is_new) until saved, drawn with markup_draw: the
  same glyph paths and strokes as the written appearance stream, so screen and file match.
- M5: Settings dialog is under Tools > Settings (with the tools), not Edit.
- M5: `Polyline` clashed with the wingdi.h function once d3d11.h was included next to our
  render headers; the type is now `FlatPath`.
- M5 GUI test options: --test-text x y text, --test-date x y, --test-line x0 y0 x1 y1,
  --test-stamp n x y (display points on page 1), --test-save-stamp (names it "Test stamp", not
  saved to AppData).
- M6: `src/app.rc` holds what both exes share (icon, version info, manifest) and is included by
  `src/cli/cli.rc` and `src/gui/gui.rc`, which set the description and file name. rc.exe runs
  from the repo root with `/I src`, so paths in the .rc files are from the root. The viewer's
  resources also hold the icon font (RCDATA), loaded with FontDataOwnedByAtlas = false.
- M6: The manifest sets PerMonitorV2, so the ImGui_ImplWin32_EnableDpiAwareness call is gone.
- M6: The icon is a red seal with a white rubber stamp (was 判 until the owner asked for a stamp,
  2026-12-08), drawn with a throwaway PIL script at 16-256 px; sizes under 32 px drop the inner
  ring and use a larger stamp.
- M6: Version is in `src/version.hpp` (0.6.0); shown in `pdf help`, Help > About and the exe's
  file properties.
- M6: Long paths (the manifest's longPathAware) meant dropping every MAX_PATH buffer: the exe
  folder and Windows folder grow their buffers, the file dialogs use 32768, and the save's
  temporary file is made with CreateFileW(CREATE_NEW) instead of GetTempFileNameW.
- M6: `small` is a Windows macro (rpcndr.h), like `far`; don't use it as a name.
- Move: the GitHub repo had a README commit; the old history was merged in with
  --allow-unrelated-histories, so every commit is kept. The viewer is `hanko.exe` and the command
  line `hanko-cli.exe` (like the invoice app's pair); the viewer logged to `bin\hanko.log` (now %APPDATA%\Hanko, see Themes).

- M7: Resizing an existing markup is a display-space transform (scale about its box corner,
  then move) turned into a page-space matrix and applied to /Rect and the geometry keys, so it
  works through /Rotate. Its texture is drawn stretched, as viewers fit /AP to the new /Rect.
- M7: New markups are re-shaped from a snapshot taken when the drag starts, every frame, so
  rounding doesn't build up. Text only scales uniformly (no edge handles when text is selected).
- M7: GUI test option `--test-resize handle dx dy` (handles: top-left, top, top-right, right,
  bottom-right, bottom, bottom-left, left, line-start, line-end); one per run. Checked: new text
  10 pt to 17.3 pt, a line end moved, an existing FreeText on the rotated sample scaled 2.3x with
  /M set and the original bytes kept.
- M7: Cursors use ImGui's (the Win32 backend sets them): the pan cursor is the pointing hand,
  as Windows has no grab-hand cursor.
- M7 review fixes: a resize follows the mouse's movement from where the handle was grabbed (no
  jump), small boxes are moved from inside and resized from outside, Ctrl+click on a handle
  changes the selection, an existing text markup's /DA font size scales with it, line handles
  need two points, unknown `--test-resize` handle names are logged.
- M7: Not scaled on existing markups: /BS and /RD widths, Bluebeam's /DS and /RC font sizes.
  The stretched appearance is what viewers show; a viewer that rebuilds it from those keys
  would differ. Save as stamp from a scaled existing ink keeps its pen width (like new ink).
- Tab names: names over 24 characters keep the first 12 and last 9 with "..." between (the end
  of a name often tells revisions apart; ASCII dots, as the UI font may not have "…").
- Window title: always "Hanko", not the file name (owner, 2026-12-08).
- Review fixes (tab names round): a resized new markup gets /M = save time like a moved one;
  the /DA size is found by tokens (the standalone Tf operator); new ink keeps its half-pen
  margin while scaling, so the box follows the mouse exactly; the resize follows the mouse in
  display points (zoom or scroll during a drag is fine). Left as they are: `--test-resize` with
  an unknown handle only logs; a file name containing "##" shows cut short in its tab (ImGui
  hides the rest of a label after "##").
- Settings: menu only (Tools > Settings); the toolbar's gear button is gone (owner, 2026-12-08).
- Status bar: shows the file name, not the whole path (owner, 2026-12-08).
- Stamps panel: one selectable covers each stamp's name and preview, so the whole entry
  highlights and is clickable (owner, 2026-12-08).
- Hand tool (H): left drag pans like the middle button; hand cursor over the pages. The viewer
  pans with the left button when the editor sets `left_button_pans` (owner, 2026-12-08).
- Speed: debug builds render about 10x slower than release (a page: ~500 ms vs ~50 ms), so
  zoom feels slow in debug. Build `release` when the owner tries the app.
- Properties (owner, 2026-12-08): one window for the app (Tools::show_properties), sized to its
  contents (fixed label and value columns, long text wraps), opened next to the selection
  (right of it, else left, else the right edge). From the command line (`--select`) it opens
  once the page is laid out.
- Hand-tool review fixes: thin selections shrink from corners (a side already under the
  minimum doesn't block), a move or resize stops on Escape, Delete, a cleared selection or a
  tool change, the Hand cursor only when no other item has the mouse, `--test-resize` resets
  its handle per option. Not done: the full path in the tab tooltip (owner wants the name).
- M8: A snapshot file is a one-page PDF the size of the box: a white rectangle, then /Snap, a
  form XObject holding the source page's whole content stream with /BBox = the box in the
  source page's space (clips) and /Matrix = page space to the box (y up), plus the page's
  resources copied (pdf_copy: references followed, renumbered; pages and the catalog are never
  followed). Placing copies that page into the update as the appearance form, turned by the
  target page's /Rotate like text and fitted to /Rect.
- M8: A snapshot of the sample's table copies its fonts: about 100 KB per placed snapshot.
  Each placed copy carries its own objects (no sharing between placements yet).
- M8: Markup carries the snapshot PDF bytes (Markup::snapshot) so drawing and writing need
  nothing else; stamps.ini keeps the file name (`kind = snapshot`, `file = ...`), the files sit
  in `snapshots\` next to it. Deleting a stamp leaves its snapshot file (harmless).
- M8: CLI `snapshot <from.pdf> <page> <x> <y> <w> <h> <in.pdf> <out.pdf> <page> <x> <y>`; GUI
  `--test-snapshot x y width height px py` (page 1, names it "Test snapshot", places it).
- M8 review fixes: an unreadable snapshot file keeps its stamp's reference (left out only when
  placing), placed copies don't carry the stamp's file name, non-finite numbers are refused, a
  snapshot drag released elsewhere is dropped, pdf_write_new checks the object numbers. Left
  for later: placed copies of one snapshot don't share objects (each carries its fonts); a
  resize re-renders the snapshot every frame; unused snapshot files aren't removed.
- M9: The title row is ImGui's menu bar: the icon is drawn (a red circle with the stamp glyph;
  the .ico isn't decoded, as the Windows SDK may not decode images here), then the menus, then
  minimize/maximize/close drawn as thin lines like Windows' own. WM_NCCALCSIZE keeps the side
  and bottom borders and drops the caption; maximized, the top moves down by SM_CYFRAME +
  SM_CXPADDEDBORDER. WM_NCHITTEST: top 4 px resize, icon HTSYSMENU, the gap between the menus
  and the buttons HTCAPTION, the maximize button HTMAXBUTTON (its hover/click come as
  non-client messages, handled in window_proc). Checked on the live window with
  SendMessage(WM_NCHITTEST) from PowerShell.
- M9 review fixes: all three window buttons are Windows' hit-test codes (HTMINBUTTON,
  HTMAXBUTTON, HTCLOSE) handled on WM_NCLBUTTONUP, so they work behind ImGui dialogs and
  double-clicks never reach DefWindowProc; the icon drags (HTSYSMENU's menu froze the loop);
  a 1 px gap for an auto-hide taskbar when maximized; a minimum window size (menus + buttons);
  the Properties window keeps the mouse where it overlaps the row; layout rescaled on a DPI
  change until the next frame; the close button's hover isn't clipped.
- Stress round: soak 180 s / 13,899 frames: private memory flat at 280-310 MB, handles 277-279,
  GDI 16 / USER 17 throughout. At rest: 59 MB with no file, 85 MB at 100%, 200 MB at 800%.
- Stress round: corpus of 133 PDFs (pdf.js and pypdf test files, IRS forms, arXiv, checklists
  from Excel/Word/LibreOffice, a NASA scan): no crash or hang; stamp and snapshot keep the
  original bytes everywhere; pypdf strict mode opens every stamped output. Left: Type 1 / CFF
  font programs (substituted), CID-keyed CFF text, Type 3 fonts, patterns and shadings, CCITT,
  JBIG2 and JPX images, form fields without appearances.
- Stress round: GUI agent ran 183 scenarios (447 runs); all key and position checks pass.
- JPEG: checked against Pillow's decoder: 55-67 dB PSNR for 4:2:0/4:2:2/4:4:4, grey, CMYK,
  restart markers, progressive. Chroma is interpolated (bilinear) like libjpeg; nearest gave
  ~30 dB.
- Images: an image is decoded once per RenderCache (XObjects; image masks aren't cached because
  they take the fill colour). Each device pixel takes the sample under its centre; an image more
  than twice the size it is drawn at is box-averaged first.
- Stress round review fixes: image sizes checked per side before multiplying (2^32 x 2^32
  wrapped to 0); the image cache has a 512 MB budget (cleared when full) and an image with a
  named colour space is decoded again under other resources; inline images with too many keys
  are skipped; inline /DCT gets its default 8 bits; colour keys on 16-bit images compare the
  full sample; far-away image corners are clamped before int conversion; --test-soak checks its
  number and only deletes what it placed.
- Speed: fills take the colour directly under full coverage and blend without a division over
  opaque pixels; 8-bit RGB images are copied without colour conversion; JPEG Huffman codes up
  to 9 bits come from a lookup table and DC-only blocks skip the IDCT. A 1.3 MP progressive
  JPEG decodes and draws in ~145 ms; the heaviest corpus page (7 large images with soft masks,
  76 page-size fills) takes ~1.4 s at 72 dpi, once (images stay in the render cache).
- Memory: fills and clip masks are computed in bands of 256 rows, so the coverage buffers
  (8 bytes a pixel) stay a few MB instead of ~130 MB for a page-size shape at 800%. Output is
  bit-identical. Lowering the whole-page texture limit from 4096 to 2048 px saved only ~20 MB
  at 400% and made panning re-render, so it stays at 4096. Memory at rest: 82 MB at 100%,
  183 MB at 800% (page texture, markup textures, D3D).
- Measuring: frame rates during the soak drop ~10x while the fuzz agent's six workers use the
  CPU; time things when nothing else runs.
- Fuzzing (AddressSanitizer build of the CLI, ~2 h): random and structure-aware mutation of
  seeds (xref tables/streams, object streams, predictors, TrueType/CID fonts, incremental
  updates, the sample). No ASan report. Crafted files found: recursion through reference
  chains (pdf_copy now uses a work list), /Length and object-stream chains (load depth 32), a
  trailer /Size near INT_MAX (new objects numbered from the real xref size), composite glyph
  bombs (1024 parts per outline), form fan-out (100k forms per render), clip masks and q
  nesting (1024 saved states; masks replaced when unused), an overflowing CID /W range (CIDs
  clamped to 0-0xFFFF), Flate bombs (256 MiB per stream and per page), streams without
  endstream (offsets found once, never past the next object), quadratic object-stream headers
  (cached), dashes counted per stroke. Still slow but bounded: 50 chained xref streams that are
  each a Flate bomb (~28 s), thousands of page-size clips (~8 s), millions of tiny dashes (~5 s).
- Fuzz-fix review: a form isn't drawn past the saved-state limit (its matrix and clip would
  leak out); annotations get their own form budget, and running out is logged; a spent dash
  budget drops the rest of the path instead of drawing it solid; the "stop at the next object"
  rule only applies to streams without endstream; the endstream cache is cleared on reload;
  objects that fail only because of the depth limit aren't marked failed; duplicate entries in
  an object stream header keep the first; annotations save the page state on the stack (its
  clip mask could be freed while an annotation was drawn).
- Signature pad: 240 x 80 pt drawn at 2 px a point (times the monitor scale), so a mouse
  signature is about stamp size when placed. Points recorded every 0.5 pt like the Pen tool; a
  click alone is a one-point stroke, drawn and saved as a dot (round cap). The pad draws round
  dots at every point so it looks like the saved ink's round caps and joins.
- Themes: src/gui/theme.* holds a palette per theme (designated initializers) mapped onto all
  of ImGui's colours, plus what we draw ourselves (viewer background, page shadow, title-row
  name, per-tool colours, the Matsuri shippo pattern). Concept themes use a flat toolbar with
  dividers and move the stamps help into a tooltip. The style is swapped between frames.
- Fonts: one ImGui font per ThemeFont, chosen with io.FontDefault. Segoe UI gets Yu Gothic
  merged in for Japanese text. UD Digi Kyokasho's .ttc holds N, NP and NK faces; NP (face 1)
  is the proportional one. Like most Japanese fonts it draws U+005C as yen and U+007E as
  overline (JIS X 0201), so those two are excluded (GlyphExcludeRanges) and come from Segoe UI;
  paths showed C:¥Users before.
- Turned text (the folded stamps strip): AddText, then the new vertices turned a quarter about
  the text's corner. ImGui drops glyphs outside the clip rectangle before that, and a
  cpu_fine_clip_rect is only intersected with the current one, so the text is drawn inside its
  own PushClipRect(..., false) that covers it both level and turned.
- Owner's stamps (2026-12-09): his initials and signature, the other person's, and four
  Node text stamps, saved into %APPDATA%\Hanko\stamps.ini with `save-stamp` from the work
  sample and by hand. Sample details stay out of this public repo.
- pypdf prints "Xref table not zero-indexed" for every file we update: our update's xref
  section starts at the first changed object, which §7.5.4 allows; strict mode opens them.
- Type names must be unique across all of src/, not only file names: two structs with the
  same name in different .cpp files are one type to the linker (ODR), and their implicit
  constructors get merged.
- Author (/T): ISO 32000-1 §12.5.6.2 "shall identify the user who added the annotation". The
  work sample (Bluebeam) has one author (the work login id) on every markup, both people's.
  Hanko defaults to the Windows user name; a stamp's own author covers a second signer on the
  same computer.
