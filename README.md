# Previewer

Fast file previews for the Windows Explorer preview pane (`Alt+P`). A native C++20 DLL
with no browser engine and no runtime to install.

| Format | Extensions |
|---|---|
| Markdown (GitHub flavour) | `.md` `.markdown` `.mdown` `.mkd` |
| SVG | `.svg` |
| C, C++ | `.c` `.h` `.cpp` `.cc` `.cxx` `.hpp` `.hh` `.hxx` `.inl` `.ipp` `.ixx` `.cppm` |
| C# | `.cs` `.csx` |
| Java, Go, Rust | `.java` `.go` `.rs` |
| JavaScript | `.js` `.mjs` `.cjs` `.jsx` |
| TypeScript | `.ts` `.mts` `.cts` `.tsx` |
| Python | `.py` `.pyw` `.pyi` |
| SQL | `.sql` |
| CSS | `.css` |
| JSON | `.json` `.jsonc` `.json5` `.geojson` |
| XML | `.xml` `.xsd` `.xsl` `.xslt` `.xaml` `.csproj` `.vcxproj` `.props` `.targets` `.config` `.resx` |
| YAML, TOML | `.yaml` `.yml` `.toml` |
| INI | `.ini` `.cfg` `.conf` `.properties` `.editorconfig` |
| Shell, PowerShell, batch | `.sh` `.bash` `.zsh` `.ps1` `.psm1` `.psd1` `.bat` `.cmd` |
| CMake | `CMakeLists.txt` `.cmake` |
| Plain text | `.txt` `.text` `.log` |

`.html` and `.htm` are left to Windows, which shows the rendered page. HTML code blocks in
Markdown are highlighted.

## Build and install

Needs Visual Studio 2022 with the C++ workload. Build output goes to `R:\previewer-build`
(change `binaryDir` in `CMakePresets.json` if you have no `R:` drive), the result to `dist\`.

    scripts\build.cmd         build, test and copy to dist\
    scripts\register.cmd      on, for the current user
    scripts\unregister.cmd    off; restores the handlers it replaced

Run `register.cmd` again after an update that adds or fixes file types.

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
| Mouse drag, double-click, `Shift` + click, `Ctrl` + `A` | Select text |
| `Ctrl` + `C`, `Ctrl` + `Insert` | Copy |
| `Ctrl` + `F` | Search; `Enter` or `F3` for the next match, with `Shift` for the previous one |
| `Esc` | Close the search box, or clear the selection |
| `S` | Markdown, SVG: switch between the formatted view and the source |
| `B` | SVG: light or dark background |

Click in the preview first, so that it gets the keys. Right-click for a menu of these commands.

## Try it without installing

    dist\preview_host.exe samples\demo.md
    dist\preview_host.exe samples\sample.svg --dark --png out.png

SVG files are drawn by `previewer_svg.exe`, which must stay next to the DLL. A file that crashes it,
or needs more than 5 seconds or 768 MB, is shown as source.

`preview_host` loads the DLL as Explorer does. `--stress N` checks for leaks.

## Known limits

- Images linked from Markdown are not shown, only embedded `data:` ones: Explorer gives a
  handler the file's content, not its folder, and nothing is downloaded.
- SVG: the CSS `font:` shorthand, filters and scripts are not supported by lunasvg.
- `.ts` is also a video format. Video files get a short notice instead of a preview.
- Very complex SVGs that exceed those limits show their source instead of a picture.
- Text in an SVG image cannot be selected or searched; press `S` for its source.

Licences: [third_party/README.md](third_party/README.md).
