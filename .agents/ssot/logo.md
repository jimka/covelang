# Logo

The mark is a C, a cove seen from above, with a boat, the dot, coming in and sending a wave ahead of it; it is also the capital C of the written name.

## Decisions

The mark and its colours (user decisions, 2026-12-31): the dot stands inside the mouth of the C, so that "ove" follows at normal letter spacing, in lowercase, smaller than the C and on its baseline, and the colour set is Harbour: teal land, lighter teal water and a coral dot. The website's header shows the written name, with the mark as its C, in place of the mark and the site's name beside it. The wave is there at every size, the favicon included: it sets the mark apart from other logos of a C with a dot.

## Plan choices

Not the user's: the files of `docs/logo/`, each an SVG written by hand:

| File | Use |
| --- | --- |
| `cove.svg`, `cove-dark.svg` | the name, for light and for dark grounds; the README shows the one that fits the reader's theme, the website's header the dark one |
| `favicon.svg` | the mark with thicker lines and a larger dot, in the colours of the browser's theme |
| `icon.svg` | the mark on a dark tile; `editors/vscode/icon.png`, the extension's icon, is this file at 256 by 256 pixels, and a change to one renders the other anew |

The favicon's lines are thicker because the mark's own wave is only a faint line below about 24 pixels. The colours are `#0b4a5a`, `#2a9fad` and `#f95f3d` on light, the last two dark enough for a contrast of 3:1 on white, and `#f3ead7`, `#4cc3cf` and `#ff7d5c` on dark, whose ground is `#0a2f3a`. The website takes its header, link and hover colours from them (`docs/stylesheets/cove.css`).

No search for similar logos or trademarks has been made.
