# Third-party code

| Library | Version | License | Used for |
|---|---|---|---|
| [md4c](https://github.com/mity/md4c) | 0.6.0 | MIT | Markdown parsing |
| [lunasvg](https://github.com/sammycage/lunasvg) | 3.5.0 | MIT | SVG parsing and rendering |
| [plutovg](https://github.com/sammycage/plutovg) | bundled with lunasvg 3.5.0 | MIT; contains FreeType raster code (FreeType License) and stb (MIT / public domain) | 2D rasterizer used by lunasvg |

Only the sources needed for the build are kept.

## Local changes

Search for `PREVIEWER PATCH`. Re-apply when updating:

- `lunasvg/source/svgelement.cpp`, `loadImageResource`: external image files are
  never opened. Upstream passes `href` to `fopen`, so an untrusted SVG could make
  the previewer read local files or connect to a UNC share. `data:` images still work.
