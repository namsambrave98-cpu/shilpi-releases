# Sheet templates

A sheet template is a border and title block that goes on a page of any size. Three are built in: **Engineering**,
**Engineering strip** and **Plain border**. Your own are `.shtemplate` files, read from

- `share/design-studio/templates` beside the program, and
- the `templates` folder among your settings (on Windows `%LOCALAPPDATA%\Akriti\templates`).

*Add a template file...* in the *New sheet from template* window copies one there. A file with the same `name` as a
built-in template replaces it.

## The file

JSON. Lengths are mm on paper, measured from the lower left corner of the title block.

```json
{
  "name": "Workshop",
  "about": "Shown as a tooltip",
  "width": 180, "height": 30,
  "margin": 10,
  "frame": "around",
  "font": "Arial",
  "elements": [
    {"rect": [0, 0, 180, 30], "w": 0.35},
    {"line": [90, 0, 90, 30]},
    {"text": "PROJECT", "at": [2, 24], "h": 2.5, "bold": true},
    {"field": "Project", "at": [2, 16], "h": 3.5, "value": "Project name"},
    {"field": "Date", "at": [178, 4], "h": 2.5, "align": "right", "color": "#1F4E9E"},
    {"fill": [[92, 2, 100, 2, 96, 10]]}
  ]
}
```

- `frame`: `around` (a border round the whole sheet inside the margin), `above` (round the space above the block) or
  `none`.
- `strip`: `true` for a column down the right side instead of a box in the corner.
- `w` is the line width, `h` the height of capitals, `at` where the letters stand.
- `from`: `block` (the default), `left` (from the lower left corner inside the margins) or `top` (down from the top of
  a strip).
- A `field` is filled in per sheet: double-click it in the drawing, or use *Layout text* in 3D. `Date` starts as today;
  `PageNumber` and `NumPages` count the sheets.
- `fill` is one or more outlines as `x, y, x, y, ...`; an outline inside another is a hole. Use it for a logo.

The block keeps its size on large paper and shrinks on paper narrower than itself.
