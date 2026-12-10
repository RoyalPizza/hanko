# Handoff

State at the end of the last session, so a new session can pick up without the old conversation.
Update it after every finished task and before stopping.

Last updated: 2026-12-10.

## Where we are

- Milestones 0-9 and the move done, committed and pushed; each reviewed (code-review skill) and fixed
  before commit. History scrubbed of work-PDF details and pushed to origin (2026-12-08).
- M4 (editor core): markups as their own clickable layer, select/move/delete, read-only toggle
  for existing markups (off by default), context menu, wheel zoom + middle pan, tabs with a `*`
  for unsaved changes, Save / Save As (one incremental update), properties window, idle sleep.
- M5 (tools and stamps): toolbar Select/Text/Date/Line/Pen (Esc back to Select), colour and
  sizes; stamps panel on the right (keys 1-9, preview, drag to reorder, rename, delete); stamp
  follows the mouse; Save as stamp from the context menu; Tools > Settings (author, date format).
  Settings and stamps in %APPDATA%\Hanko\hanko.ini / stamps.ini.
- M6 (Windows integration): red seal icon with a rubber stamp (assets/hanko.ico) on both exes,
  the window and the taskbar; version info (src/version.hpp, now 1.3.0); manifest (asInvoker, Win10/11, PerMonitorV2,
  long paths, common controls); the icon font is embedded in the viewer; Help > About.
- M7 (resize and cursors): handles on the selection (corners uniform, edges stretch, no edge
  handles with text; a new line alone gets end handles); new text scales its font size, ink and
  lines their points; existing markups get a transform of /Rect + geometry keys, /DA font size
  for text, /M. Cursors: resize arrows, move arrow, hand while panning. `--test-resize`.
- Tab names: long names shortened in the middle, full file name in a tooltip. Window title is
  "Hanko"; status bar shows the file name; Settings only in the Tools menu; stamps panel
  entries selectable as a whole; Hand tool (H) pans with a left drag; one Properties window,
  sized to fit, opened next to the selection.
- Build `release` for the owner to try: debug renders ~10x slower.
- M8 (snapshot stamps): Snapshot tool (camera) copies a box of any open page (vector, no
  markups, white background) into a new stamp; placed as one /Subtype /Stamp, /IT
  /StampSnapshot annotation. CLI `snapshot`. Owner still to check one in Foxit.
- M9 (menus in the title bar): one row with the icon, menus and window buttons; the standard
  title bar is gone (custom WM_NCCALCSIZE / WM_NCHITTEST in gui_main).
- Stress round (owner asked for hours of testing, 2026-12-08): images (XObjects, inline,
  masks), JPEG baseline + progressive, ASCIIHex/ASCII85/LZW/RunLength, /ToUnicode for
  substitute fonts, soak mode (--test-soak), GUI-agent fixes. Corpus, GUI and soak results are
  in TASKS.md notes. Remaining gaps: Type 1/CFF programs, Type 3, patterns/shadings,
  CCITT/JBIG2/JPX, form fields without appearances. Fuzzing (ASan, ~94k cases) found no
  memory-safety bugs; crafted-file crashes, hangs and memory bombs it found are fixed.
- Pushing and releases (owner, 2026-12-08): push after committing, no need to ask. At major
  milestones or when the owner wants a build: bump src/version.hpp, release build, tag and
  `gh release create vX.Y.Z bin\hanko.exe bin\hanko-cli.exe`. v0.8.0 = M8, v0.9.0 = M9,
  v0.10.0 = stress round, v0.11.0 = signature pad, themes, UI polish,
  v0.12.0 = typing as it looks, date preview, basic colours, replace stamps, save-stamp,
  v0.13.0 = single instance, Add Blank Page, stamp-drag auto-scroll, BitReader ODR fix,
  v0.13.1 = log in %APPDATA%\Hanko with more logging, v1.0.0 = first release for real use
  (owner, 2026-12-09; same code as 0.13.1 plus the README), v1.1.0 = stamp author,
  page-tree fixes.
- Signature pad (2026-12-09, in v0.11.0): "New signature..." in the stamps panel and
  Tools menu opens a pad; the drawing is saved as an ink stamp. Owner to try it.
- Themes and UI polish (branch `ui-clean`, merged into main, v0.11.0, 2026-12-09):
  src/gui/theme.* with Matsuri (the default, owner's favourite), Graphite, Daylight, Washi
  and Classic (the old look), picked in Tools > Settings (live preview), saved as `theme` in
  hanko.ini. Owner chose
  them from 7 concepts (also tried: Sakura, Treasure Map, Neon Tokyo); owner likes fun,
  colourful software (LDtk) and Japan / anime / One Piece. Also: no letter keys for the tools
  (only 1-9 for stamps, Ctrl+O / Ctrl+S, Ctrl+= / Ctrl+- to zoom; Esc, Delete, Ctrl+W and
  page keys kept; Ctrl+0/1/2 removed),
  "Edit existing" checkbox, toolbar centred with dividers, stamps panel folds to a strip,
  tab right-click menu (Close / Close Others / Close All), a ⌄ list of open files at the
  right of the tab row, our own pan cursor (open hand / fist). Screenshots of the concepts
  in docs/ui-concepts/ (a made-up checklist, not a work file).
- Owner's stamps are in %APPDATA%\Hanko\stamps.ini (his and another person's initials and
  signatures, four Node text stamps), made from the work sample with the new CLI `save-stamp`
  and by hand. Sample details stay out of this public repo. Adding initials and signatures
  as stamps is the app's purpose: do it when asked, don't hold back.
- v0.12.0 (2026-12-09): Matsuri as default theme, Ctrl+0/1/2 removed, save-stamp, /DS text
  colour, no Date stamp, Date tool ghost, 8 basic colours, typing shown
  as it will look, replace a stamp by saving under its name, Escape to Select while typing,
  file description "Hanko" and taskbar app id "RoyalPizza.Hanko"; company "RoyalPizza".
- Since v0.12.0: single instance (Open with / double-click add tabs to the running Hanko),
  several dropped files open together; Add Blank Page (src/pdf/pdf_pages.*, CLI
  `add-page`). Committed a248fdc.
- Stress round 2 (2026-12-09, owner: "spend the next few hours stress testing"; owner thinks
  Hanko is nearly ready for real use): three agents on a test bed in the session scratchpad
  (exes copied from a248fdc, their own APPDATA): viewer/app soak and edge cases, PDF
  correctness on a public corpus (add-page, stamps, pypdf + page-tree checks), ASan fuzzing of
  pdf_pages / /DS / INI in a worktree. Stopped early by the owner (2026-12-09); the only
  finding was the ODR BitReader overflow (fixed). All released as v0.13.0. Next: rerun the
  corpus and soak testing that was cut short, before calling Hanko ready for real use.
  Later maybe: register for "Open with" PDFs (per-user registry, Settings button); owner
  deferred it.
- README rewritten (2026-12-09) with screenshots in docs/screenshots, made with a throwaway
  APPDATA of demo stamps ("J. Sample", JS initials, a made-up signature): never the owner's
  real initials or signature in the public repo.
- v1.1.0 (2026-12-09): Add Blank Page check on 166 public PDFs passed; page-tree fixes from
  it; stamp Properties with an optional per-stamp Author (owner's decision; CLAUDE.md rule
  updated). Owner's open check: at work, make Settings > Author match what Bluebeam writes
  there (the sample shows a numeric login id).
- Branch `next` (merged into main and deleted 2026-12-10; name branches for their work, not "next"): stamp import/export,
  quieter Save as stamp, cream cards behind stamp previews (owner's pick), drop line for
  reordering, panning past page edges, the toolbar shaking fix (all released as 1.2.0). Since
  then: undo / redo, stress-tested with `--test-undo-stress` (real mouse drags and
  Ctrl+Z/Y, each frame checked against a model of the history). Keyboard nudging of markups
  doesn't exist; if added, the owner hasn't decided how it counts for undo. Release only when
  the owner says.
- v1.3.0 (2026-12-10): undo / redo (stress-tested), recent files listed in the File menu
  (last 7, in %APPDATA%\Hanko\recent.ini), the resize undo fix. Branch `recent-files` merged
  into main and deleted.
- Next: nothing planned. Ideas: a pure Win32 branch "just for the heck of it" (owner).
- Open owner checks: Foxit check of `annotate` (M1), `render` (M2), a resized copy (M7); try
  the viewer and its cursors; later review whether text should resize by font size (M7).
- dev-standards cpp.md has an uncommitted edit (simple #define constants allowed) for the owner
  to review and commit.

## Repo state

```
.gitignore          bin/, obj/, samples/
.gitattributes      LF, CRLF for .bat
.clang-format       the standard's formatting; run clang-format -i after edits
build.bat           debug / "release" build, finds MSVC via vswhere
compile_flags.txt   clangd flags, keep in step with build.bat
src/cli/            hanko-cli.exe: main (dispatch), commands (info dump annotate render test), tests
src/gui/            hanko.exe: gui_main (window, tabs, menus, toolbar, dialogs), editor (markup
                    layer, selection, tools on the page, save), tools (toolbar tools, stamps panel,
                    settings), viewer (layout, zoom, pan), texture
src/stamp/          stamp (stamps as groups of markups, stamps.ini), markup (fit, draw, read back,
                    write new markups and move/scale/delete existing ones), snapshot (copy part
                    of a page as a small PDF, turn it into an appearance form)
src/ini.*, src/settings.*   hand-parsed INI; settings in %APPDATA%\Hanko
src/app.rc, src/app.manifest, src/cli/cli.rc, src/gui/gui.rc   Windows resources
src/version.hpp     version and resource ids
assets/hanko.ico    app icon
third-party/imgui/  Dear ImGui, git submodule at v1.93.1 (clone with --recursive)
third-party/fontawesome/  icon font (fa-solid-900.ttf) and its license
src/log.*           log_info/warning/error (stderr), log_output/_bytes (stdout)
src/utf8.*          UTF-8 <-> UTF-16 at the Windows edge
src/file.*          file_read_all, file_write_all (temp + MoveFileExW), file_same
src/compress/       checksum (Adler-32), inflate, deflate (fixed Huffman + LZ77)
src/pdf/pdf_header.*     %PDF- header and version
src/pdf/pdf_object.*     object model; DICT keys/values as parallel arrays
src/pdf/pdf_lexer.*      tokens, §7.2
src/pdf/pdf_parser.*     objects, indirect objects, stream start
src/pdf/pdf_xref.*       xref tables, xref streams, hybrid, /Prev chain, rebuild by scanning
src/pdf/pdf_document.*   open, object cache, object streams, stream decoding, page tree
src/pdf/pdf_filter.*     FlateDecode + PNG/TIFF predictors (others report unsupported)
src/pdf/pdf_serialize.*  objects back to PDF syntax
src/pdf/pdf_writer.*     incremental update (xref table or xref stream to match the file)
                         and new files (snapshots)
src/pdf/pdf_pages.*      blank pages inserted in memory, written into the page tree
src/pdf/pdf_copy.*       copy objects between PDFs, following and renumbering references
src/pdf/pdf_date.*       current local time as a PDF date
src/render/              geometry, path, raster (coverage), stroke, bitmap (BMP), pdf_render
src/font/                font_truetype, font_encoding (WinAnsi, glyph names), pdf_font
CLAUDE.md           binding rules for agents
docs/design.md      design, milestones 0-4+
docs/TASKS.md       task list per milestone, notes
docs/handoff.md     this file
docs/sample-findings.md   what the sample PDF contains and how its markups are stored
samples/            one sample PDF (ignored by git, work document)
```

Git repo on `main`, remote `origin` (GitHub). Clone with `--recursive` (ImGui submodule).
`samples/` is not in git: copy the sample PDFs in by hand.

## How to check things

- `.\build.bat` (debug) or `.\build.bat release`, by full path from PowerShell.
- `bin\hanko-cli.exe test`: 202 checks, must all pass.
- `bin\hanko.exe <file> [--zoom percent] [--page n] --screenshot out.bmp`: viewer check. Logs:
  %APPDATA%\Hanko\hanko-test.log for test runs, hanko.log (and hanko.previous.log) otherwise.
- `bin\hanko.exe <file> [--allow-editing] --test-undo-stress <gestures> <out.pdf>`: random
  edits, drags, resizes, clicks, undo/redo bursts; the log ends "undo stress: N failed" (must be
  0). The gesture count also seeds the run. Quits by itself and saves out.pdf.
- `bin\hanko-cli.exe render <file> <page> <out.bmp> [dpi]`; view BMPs by converting to PNG.
- `bin\hanko-cli.exe info|dump <file>`; `dump <file> <num> stream` writes decoded bytes to stdout.
- `bin\hanko-cli.exe annotate <in> <out> [page]`: never on an original; refuses `out == in`.

## Decisions made

- Our own PDF code: parser, writer, renderer, all decoders. No third-party code except Dear ImGui.
- Rendering: our own CPU rasterizer into an image; Dear ImGui only shows the image and draws the
  UI. Not GPU "game style" drawing.
- Zoom re-renders; pan moves the existing image; high zoom renders only the visible area.
- Saving is an incremental update appended to the original file.
- Milestones: 0 CLI, 1 PDF read and write, 2 rasterize, 3 viewer GUI, 4+ features one at a time.
- Bluebeam is only an example of another stamping app. Don't model the design on it.
- Target PDFs: mostly like the sample (checklists/forms exported from Excel/Word). Build for those.
- Only the filters the samples need (Flate). Encrypted files are refused with a clear error.
- Writer refuses files whose xref was rebuilt (damaged) for now.
- Reference viewer for checking renders and edits: Foxit PDF Reader (installed).
- The app is called **Hanko** (owner, 2026-12-08). The project moved to its GitHub repo
  (github.com/RoyalPizza/hanko, public) at `D:\royal-git\hanko`, with its history. Executables:
  `hanko.exe` (viewer) and `hanko-cli.exe` (command line). The old `D:\local-git\pdf` is no
  longer used.
- Dear ImGui is a git submodule (owner's choice), not a vendored copy.
- Toolbar icons: Font Awesome 6.7.2 Free Solid font in third-party/fontawesome (owner, 2026-12-08),
  merged into the UI font; codepoints in src/gui/icons.hpp. Embedded in hanko.exe (gui.rc).
- Project at `D:\royal-git\hanko`. Standards at `D:\royal-git\dev-standards`.
- Git: no Claude co-author line in commits. Commit only when asked.

## Environment

- Windows 11, Visual Studio Community 2026 (18.9) for MSVC, Foxit PDF Reader, clang-format 22.
- Python is available for throwaway analysis scripts outside the repo (not project code).

## Open questions

See `docs/design.md`. Only Milestone 4 questions are open (author name on markups, markups placed
for other people).

## Owner preferences

- Ask one question at a time.
- Keep answers short and direct. Don't go beyond what was asked.
