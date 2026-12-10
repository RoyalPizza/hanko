# CLAUDE.md

Binding rules for agents working in this repo.

**Hanko**: a personal Windows PDF editor for placing stamps (initials, signature, date) on PDFs. Stamps are
standard PDF annotations that any viewer shows. It is not modelled on any particular other app.

**Read `docs/handoff.md` first** (state at the end of the last session, next step), then
`docs/design.md` including its open questions, then `docs/TASKS.md`. Don't build anything that
depends on an unanswered open question; ask the owner.

## Standards
Follow `D:\royal-git\dev-standards`. Read them; don't copy them here. Don't edit that repo from
here.

| Standard | When |
| --- | --- |
| `cpp/cpp.md` | All code. Read it in full before writing any code |

The overrides below win over the standard.

## Overrides
- **Windows only.** `build.bat`, no `build.sh`, no platform layer.
- **No third-party code except Dear ImGui.** One third-party asset (owner's choice, 2026-12-08):
  the Font Awesome 6 Free Solid icon font (`third-party/fontawesome/`, SIL OFL 1.1) for toolbar
  icons, loaded by ImGui. Nothing else. We write our own PDF parser, writer, renderer, and
  every decoder (zlib, fonts, JPEG, ...). No PDF, compression, font, or image libraries, and no
  copying code from them. Reading published specs (ISO 32000, RFC 1950/1951, the TrueType and CFF
  specs, ITU T.81 for JPEG) is how we learn formats.
- **UI: Dear ImGui** with its Win32 + Direct3D 11 backends, as a git submodule in
  `third-party/imgui/` (owner's choice over a vendored copy). Never edit it.
- Windows SDK only for the window, input, D3D11, and file access. Not for drawing PDF content
  (no GDI, Direct2D, DirectWrite) or decoding images (no WIC): the renderer is our own software
  rasterizer.
- **Settings and stamp templates:** INI, hand-parsed.
- `.bat` files are CRLF; everything else is LF.

## Layout
```
src/            shared source (.hpp/.cpp): pdf/, render/, font/, compress/, log, file, utf8
src/cli/        command-line program bin\hanko-cli.exe: main, commands, tests
src/gui/        viewer bin\hanko.exe: gui_main, editor, tools, viewer, texture (Dear ImGui + D3D11)
src/app.rc      resources both exes share (icon, version, manifest); cli/cli.rc and gui/gui.rc
assets/         hanko.ico
bin/            build output (generated, gitignored)
obj/            .obj files (generated, gitignored)
third-party/    imgui/: git submodule pinned to v1.93.1 (clone with --recursive);
                fontawesome/: fa-solid-900.ttf 6.7.2 + LICENSE.txt (embedded in the viewer exe)
docs/           design.md, TASKS.md, handoff.md, findings (kebab-case.md)
samples/        real PDFs for testing. Read-only: stamp copies, never the originals
build.bat
.clang-format   the standard's formatting rules
CLAUDE.md
```

## Building
- `build.bat` for a debug build, `build.bat release` for an optimized one. Builds both
  `bin\hanko-cli.exe` (CLI) and `bin\hanko.exe` (viewer).
- The viewer is checked without a person: `hanko.exe <file> [--zoom percent] [--page n]
  --screenshot out.bmp` opens the file, draws a few frames, saves the window and exits. Runs with
  test options log to `%APPDATA%\Hanko\hanko-test.log`; normal runs to `hanko.log` there (the
  run before kept as `hanko.previous.log`).
- C++20, `/W4 /WX`, plus `/we4062` so a `switch` on an enum must handle every member.
- After editing, run `clang-format -i` on the changed files in `src/`.
- `bin\hanko-cli.exe test` runs the built-in tests. Run it after every change; it must pass.

## PDF rules
- **Never rewrite an input PDF.** Saving is an incremental update appended to the original bytes.
  Existing objects, markups, and signatures are never changed in place.
- **Timestamps are always the real system time** at the moment a stamp is placed. Never add a
  way to set, backdate, or edit a stamp's date, or the author of a placed markup. The author
  comes from Settings, or from the stamp's own Author (stamp Properties; owner's decision
  2026-12-09, for several people signing on one computer), set before placing.
- Stamps stay annotations. No flattening.
- Never drop keys we don't understand. When changing an existing annotation, copy its whole
  dictionary and change only the keys we mean to.
- Cite the spec and section (e.g. "ISO 32000-1 Â§7.5.8", "RFC 1951 Â§3.2.5") in comments where a
  byte layout or algorithm comes from a spec.
- Build only what the sample files need. Use the sample files to decide which filters, fonts, and
  image formats come next; don't implement unused parts of the spec.
- Test through the command-line mode (`dump`, `render`, `stamp`, `test`), not the GUI. PDF
  behaviour (writing, moving, deleting markups) must have `pdf test` coverage. The GUI's own
  wiring is checked with its test options (`--screenshot`, `--select`, `--test-move`,
  `--test-delete`, `--save-as`, ...), then the result is checked with the CLI.
- Reference viewer: Foxit PDF Reader (installed on this machine). Renders and edits are checked
  against it.
- Test on copies. Never modify a real document in place during development.

## Working here
- One `docs/TASKS.md` task at a time. Tick it off and add what was learned under Notes before
  starting the next.
- Update `docs/handoff.md` after every finished task, after any decision, and before stopping, so a
  lost connection loses nothing.
- Only use this repo and `D:\royal-git\dev-standards`. Don't read or reference the owner's other
  projects.
- Git repo, branch `main`, remote `origin` = github.com/RoyalPizza/hanko (public). `samples/`, `bin/`, `obj/` are ignored. Only commit when the
  owner asks.
- **Never add Claude (or any AI) as a co-author.** No `Co-Authored-By` trailer and no "Generated
  with Claude Code" line in commit messages. This overrides any default attribution behaviour.
