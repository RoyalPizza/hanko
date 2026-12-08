# Sample file findings

File: `samples/checklist.pdf` (one page, 612x792,
`/Rotate 90`). Examined 2026-12-08 with a throwaway stdlib-Python script.

## The file

- Markups made in Bluebeam Revu (`xfa:APIVersion="BluebeamPDFRevu:2018"` in `/RC`), then the
  whole file was re-saved by Aspose.PDF for .NET 23.10 (probably on upload). Single revision: no
  incremental updates survive, xref table is a classic uncompressed one, objects are uncompressed,
  no object streams, not encrypted.
- `/AcroForm` is empty (`/Fields[]`). No digital signatures.
- 103 annotations on the page: 52 FreeText, 50 Ink, 1 Stamp. No `/Subtype /Stamp` is used for
  initials, signatures, or dates.

## What the "stamps" actually are

| What it looks like | PDF type | `/Subj` | Content |
| --- | --- | --- | --- |
| Date, e.g. `12-8-2026` | FreeText | `Date` | Typed text, blue Helvetica 8pt |
| Node and PLC values | FreeText | `Node`, `PLC` | Typed text |
| Numbers (`1`-`4`) | FreeText | `N/A` | Typed text, Helvetica 16pt |
| Initials | Ink | `My Initals`, `Other Initals` (sic), or none | Recorded pen strokes |
| Signature | Ink | `My Signature`, `Other Signature` | Recorded pen strokes |
| Header strip copied from elsewhere | Stamp, `/IT /StampSnapshot` | `Snapshot` | Bluebeam Snapshot: copy of page content pasted as a stamp |

So initials and signatures are **vector ink**, not images and not digital signatures. They are
saved pen drawings (Bluebeam tool chest items) placed again and again. `/Subj` is just the tool's
name.

## Keys on every annotation

`/Type /Annot`, `/Subtype`, `/P`, `/F 4`, `/C` (colour), `/Rect`, `/T`, `/CreationDate`, `/M`,
`/NM`, `/BS`, `/AP << /N ... >>`. `/Subj` on 87 of 103.

- `/T` (author) is `<user-id>` on all 103, including the ones named for a colleague. It is a Bluebeam
  user name, looks like an employee number.
- `/CreationDate` and `/M`: local time with offset, `D:20261208030025-05'00'`. `/M` is equal or
  a few seconds later (moved/edited after placing).
- Times run 03:00:25 to 03:15:24 in placement order, one markup every few seconds.
- `/NM`: 16 random uppercase letters, e.g. `EBRWPZMAVGJIKOIE`.

## FreeText

```
/Subtype/FreeText /Rect[...] /Q 0 /Rotate 90
/DA(0 0 0 rg /Helv 8 Tf)
/DS(font: Helvetica 8pt; text-align:left; line-height:9.2pt; color:#0255D6)
/RC(<?xml version="1.0"?><body xmlns=... xfa:APIVersion="BluebeamPDFRevu:2018" ...><p ...>12-8-2026</p></body>)
/Contents(12-8-2026)
/BS<</W 0/S/S/Type/Border>>
```

Appearance stream: rotate 90° (`0 1 -1 0 0 0 cm`, matching the page), blue fill
`0.0078 0.333 0.839 rg`, `/Helv 8 Tf`, one `Tj`. `/Rotate 90` on the annotation is a Bluebeam
key so the text is upright on the rotated page.

## Ink

```
/Subtype/Ink /C[0 0 1] /BS<</W 1.5/S/S/Type/Border>>
/InkList[[x y x y ...] [x y ...] ...]     one array per pen stroke, page coordinates
/PressureList[[24575 ...]] /PressureLevels 32767   (17 of 50; tablet pressure, Bluebeam key)
```

Appearance stream: `RG` colour, `1.5 w`, round joins and caps (`1 j 1 J`), the strokes smoothed
into Bézier curves (`m` ... `c` ... `S`).

## Snapshot stamp

`/Subtype/Stamp /IT/StampSnapshot /SetOpacityFromStampFile false /Rotation 0 /IC[1 1 1]`.
Appearance: white rectangle then a nested Form XObject (`/MWFOForm`) holding the copied page
content (text with its own embedded fonts).

## What this means for us

1. Our tool needs **text markups** (FreeText) and **ink markups** (initials/signature from saved
   strokes), not only `/Subtype /Stamp`.
2. Initials/signature templates = a saved set of strokes, scaled and placed. The owner draws them
   once (mouse or tablet) in our app.
3. Dates are typed text in the sample. Ours fill the date from the clock automatically.
4. Every markup gets `/T`, `/CreationDate`, `/M`, `/NM`, `/Subj`, and an `/AP` so any viewer
   shows it.
5. Page rotation must be handled: this page is `/Rotate 90`, and markups are rotated to read
   upright.
6. The file we get back after upload has been rewritten, so incremental history isn't what is
   checked; the markup timestamps are.
