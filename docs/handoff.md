# Handoff

State at the end of the last session, so a new session can pick up without the old conversation.
Update it after every finished task and before stopping.

Last updated: 2026-12-08.

## Where we are

- Milestone 0 (CLI) done 2026-12-08. `bin\pdf.exe info <file>` prints the PDF version. Debug and
  release build with zero warnings.
- Next: Milestone 1, first task in `docs/TASKS.md` (`pdf_lexer`).
- Nothing committed yet; the owner decides when.

## Repo state

```
.gitignore          bin/, obj/, samples/
.gitattributes      LF, CRLF for .bat
build.bat           debug / "release" build, finds MSVC via vswhere
compile_flags.txt   clangd flags, keep in step with build.bat
src/main.cpp        wmain, command dispatch (help, info)
src/log.*           log_info/warning/error (stderr), log_output (stdout)
src/utf8.*          UTF-8 <-> UTF-16 at the Windows edge
src/file.*          file_read_all (UTF-8 path, _wfopen)
src/pdf/pdf_header.*   %PDF- header and version
CLAUDE.md           binding rules for agents
docs/design.md      design, milestones 0-4+
docs/TASKS.md       task list per milestone
docs/handoff.md     this file
docs/sample-findings.md   what the sample PDF contains and how its markups are stored
samples/            one sample PDF (ignored by git, work document)
```

Git repo on `main`, no commits yet, no remote.

## Decisions made

- Our own PDF code: parser, writer, renderer, all decoders. No third-party code except Dear ImGui.
- Rendering: our own CPU rasterizer into an image; Dear ImGui only shows the image and draws the
  UI. Not GPU "game style" drawing.
- Zoom re-renders; pan moves the existing image; high zoom renders only the visible area.
- Saving is an incremental update appended to the original file.
- Milestones: 0 CLI, 1 PDF read and write, 2 rasterize, 3 viewer GUI, 4+ features one at a time.
- Bluebeam is only an example of another stamping app. Don't model the design on it.
- Target PDFs: mostly like the sample (checklists/forms exported from Excel/Word). Build for those.
- Reference viewer for checking renders and edits: Foxit PDF Reader (installed).
- Executable: `pdf.exe` for now; the owner picks a real name later.
- Project stays at `D:\local-git\pdf`. Standards at `D:\royal-git\dev-standards`.
- Git: no Claude co-author line in commits. Commit only when asked.

## Environment

- Windows 11, Visual Studio Community 2026 (18.9) for MSVC, Foxit PDF Reader.
- Python is available for throwaway analysis scripts outside the repo (not project code).

## Open questions

See `docs/design.md`. Only Milestone 4 questions are open (author name on markups, markups placed
for other people).

## Owner preferences

- Ask one question at a time.
- Keep answers short and direct. Don't go beyond what was asked.
