# Hanko

A small Windows app for putting stamps on PDFs: initials, signatures, check marks, dates and
text. Open a checklist, press a number key, click where it goes, save.

![Hanko with a checklist being stamped](docs/screenshots/main.png)

Stamps are ordinary PDF annotations, so every viewer (Acrobat, Foxit, Edge, a browser) shows
them. Saving appends to the file instead of rewriting it: the original bytes, existing markups
and signatures are never changed.

The name comes from the *hanko* (判子), the personal seal used to stamp documents in Japan.

## Features

- **Stamps panel**: your stamps with previews. Keys 1-9 pick the first nine, drag to reorder,
  right-click to rename or delete. Save under an existing name to replace a stamp; what is
  already stamped never changes.
- **Make stamps** from anything you placed (right-click > *Save as stamp*), draw initials or a
  signature on the signature pad, or copy part of a page with the Snapshot tool.
- **Tools**: text (shown as it will look while you type), date, line, pen, hand. Eight basic
  colours and adjustable sizes.
- **Edit what you placed**: select, move, resize, delete. Markups already in the file stay
  locked unless *Edit existing* is ticked.
- **Add Blank Page** after any page, same size and orientation.
- **Tabs** for many open files, a list of all open files, right-click to close others or all.
  Opening a PDF from Explorer adds a tab to the running Hanko.
- **Themes**: Matsuri, Graphite, Daylight, Washi and Classic.

![The four themes: Matsuri, Graphite, Daylight and Washi](docs/screenshots/themes.png)

![The signature pad](docs/screenshots/signature-pad.png)

## Download

Get `hanko.exe` from the [latest release](https://github.com/RoyalPizza/hanko/releases/latest).
It is one file with nothing to install and no admin rights needed; put it anywhere and run it.
`hanko-cli.exe` is the optional command-line tool.

Windows 10 or 11, 64-bit.

## Where things are kept

Everything lives in `%APPDATA%\Hanko`:

| File | What |
| --- | --- |
| `stamps.ini` | your stamps (plain text; snapshots in `snapshots\`) |
| `hanko.ini` | settings: author name, date format, theme |
| `hanko.log` | what this run did; `hanko.previous.log` is the run before |

When something goes wrong, the two log files are what to send.

## Command line

`hanko-cli.exe` does the PDF work without the window, for scripts and checks:

```
hanko-cli info <file.pdf>                          version, pages, sizes
hanko-cli render <file.pdf> <page> <out.bmp> [dpi] draw a page
hanko-cli stamp <in.pdf> <out.pdf> <page> <x> <y> <stamp name> | text "..."
hanko-cli add-page <in.pdf> <out.pdf> <after page>...
hanko-cli save-stamp <file.pdf> <page> <name> <annotation number>...
hanko-cli test                                     run the built-in tests
```

`hanko-cli help` lists every command. It never writes over its input.

## How it is built

Hanko has its own PDF code: parser, incremental-update writer, page renderer and the decoders
behind them (Flate, LZW, JPEG, TrueType fonts and more), written from the published specs
(ISO 32000, the RFCs, ITU T.81). It uses no PDF, image or font libraries. The window is Dear
ImGui on Direct3D 11; the pages are drawn by Hanko's own software rasterizer.

It is plain C-style C++20, built with MSVC.

### Building

Visual Studio 2022 or later with the C++ desktop workload. Clone with the submodule:

```
git clone --recursive https://github.com/RoyalPizza/hanko.git
cd hanko
build.bat release
bin\hanko-cli.exe test
```

`build.bat` alone makes a debug build. Both programs land in `bin\`.

## Third-party

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT), as a git submodule in
  `third-party/imgui`.
- [Font Awesome 6 Free](https://fontawesome.com) Solid icons (SIL OFL 1.1), in
  `third-party/fontawesome`, embedded in the exe.
