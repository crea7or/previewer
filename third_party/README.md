# Third-party code

| Library | Version | License | Used for |
|---|---|---|---|
| [md4c](https://github.com/mity/md4c) | master at `f9e5eb2` (after 0.6.0) | MIT | Markdown parsing |
| [lunasvg](https://github.com/sammycage/lunasvg) | main at `470e78e` (after 3.5.0) | MIT | SVG parsing and rendering |
| [plutovg](https://github.com/sammycage/plutovg) | main at `557a818` (after 1.3.3) | MIT; contains FreeType raster code (FreeType License) and stb (MIT / public domain) | 2D rasterizer used by lunasvg; its image reader (stb) also reads the images embedded in Markdown |
| [bcdec](https://github.com/iOrange/bcdec) | main at `80859ed` (0.985) | MIT or public domain | Compressed textures in DDS images |

Only the sources needed for the build are kept. The licence texts are installed to `dist\licenses`.

## Local changes

Both SVG libraries contain fixes that upstream has not released yet. When updating, drop those that
upstream has taken and re-apply the others.

plutovg:

- upstream pull requests 91 (surface size), 95 (array growth), 96 (large coordinates), 97 (raster bands)
- limit on the number of dashes per path
- checks for failed allocations of canvas, paint, surface and path
- memory-safety fixes in the stroker and the outline allocation
- the stroker no longer steps before the start of its curve stack (FreeType `38272bf8`)
- stb_image 2.34 instead of 2.30, with the include guard renamed

lunasvg: `graphics.cpp` throws `std::bad_alloc` when a canvas or path cannot be created.

Build settings in `CMakeLists.txt` keep SVGs from opening other files (`LUNASVG_DISABLE_EXTERNAL_RESOURCES`:
an untrusted SVG could otherwise read local files or connect to a UNC share) and limit `data:` images to
PNG, JPEG and GIF of at most 8192 pixels a side.

bcdec is unchanged. It allocates nothing and works on blocks of 8 or 16 bytes. Checked before it was added:

- 2.3 million damaged images with AddressSanitizer: no errors
- 65,536 random blocks of each format against the software renderer of Direct3D: the same for BC6H and BC7,
  within half a step of 255 for BC4 and BC5, and within two steps for BC1 to BC3
- textures of 8192 pixels a side: 0.5 to 1 second, 3 seconds for BC6H

bcdec, lunasvg and plutovg are linked only into `previewer_svg.exe`, never into the DLL. That process has
5 seconds per request, 768 MB of memory, and no access to windows or child processes.
