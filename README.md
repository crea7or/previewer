# Previewer

Fast file previews for the Windows Explorer preview pane (`Alt+P`). A native C++20 DLL
with no browser engine and no runtime to install.

| Format | Extensions |
|---|---|
| Markdown (GitHub flavour) | `.md` `.markdown` `.mdown` `.mkd` |
| SVG | `.svg` |
| C, C++ | `.c` `.h` `.cpp` `.cc` `.cxx` `.hpp` `.hh` `.hxx` `.inl` `.ipp` `.ixx` `.cppm` |
| Rust | `.rs` |
| JavaScript | `.js` `.mjs` `.cjs` `.jsx` |
| TypeScript | `.ts` `.mts` `.cts` `.tsx` |
| HTML, CSS (as source) | `.html` `.htm` `.css` |

## Build and install

Needs Visual Studio 2022 with the C++ workload. Build output goes to `R:\previewer-build`
(change `binaryDir` in `CMakePresets.json` if you have no `R:` drive), the result to `dist\`.

    scripts\build.cmd         build, test and copy to dist\
    scripts\register.cmd      on, for the current user
    scripts\unregister.cmd    off; restores the handlers it replaced

Double-click them or run them from any terminal. They start the `.ps1` scripts next to them
and pass arguments on, for example `scripts\build.cmd -Preset debug`.

Explorer keeps the DLL loaded in `prevhost.exe`. If a rebuild cannot overwrite it, close the
preview pane and end `prevhost.exe` in Task Manager.

## Keys

| Key | Action |
|---|---|
| Arrows, Page Up/Down, Space, Home, End | Scroll |
| `Ctrl` + wheel, `Ctrl` + `+` / `-` / `0` | Zoom |
| `Shift` + wheel | Scroll sideways |
| `B` | SVG: light or dark background |

## Try it without installing

    dist\preview_host.exe samples\demo.md
    dist\preview_host.exe samples\sample.svg --dark --png out.png

`preview_host` loads the DLL as Explorer does. `--stress N` checks for leaks.

## Known limits

- Images linked from Markdown are not shown, only embedded `data:` ones: Explorer gives a
  handler the file's content, not its folder, and nothing is downloaded.
- SVG: the CSS `font:` shorthand, filters and scripts are not supported by lunasvg.
- `.ts` is also a video format. Video files get a short notice instead of a preview.
- Text cannot be selected yet.

Design and next steps: [docs/PLAN.md](docs/PLAN.md). Licences: [third_party/README.md](third_party/README.md).
