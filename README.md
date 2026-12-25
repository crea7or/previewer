# Previewer

Fast previews of Markdown, diagrams, source code, tables, SVG, texture images and programs in the Windows Explorer
preview pane.
Select a file, press `Alt+P`, and read it without opening anything.

**A replacement for the Microsoft PowerToys file previews, light-years ahead** for people who read code and
documents: diagrams, search, an outline and program properties, without a browser engine.
[See the comparison](#compared-with-powertoys).

![A Markdown file in the preview](docs/markdown.png)

| Source code | SVG |
|---|---|
| ![Highlighted C++ code](docs/code.png) | ![An SVG drawing](docs/svg.png) |

| PlantUML | Mermaid |
|---|---|
| ![A sequence diagram](docs/sequence.png) | ![A flowchart](docs/flowchart.png) |

Search and outline:

![Matches of a search in C++ code, with the list of its classes and functions](docs/search.png)

- **Fast.** Native C++ and Direct2D. No browser engine, nothing else to install.
- **More than a picture.** Search, select and copy text, zoom, and switch between the formatted
  view and the source.
- **Private.** Nothing is downloaded or sent. Files on the web that a document refers to are not loaded.
- **Careful with unknown files.** Pictures are read and drawn in a separate process with time and memory
  limits.
- **Helps with reading code.** Outline, matching brackets when you click next to one, and CSS colours shown
  as colours.
- **Thumbnails** of SVG files and of the images below in folder windows.
- **Properties of programs.** Version, processor, protection features, sections, and the functions that a
  program uses or offers. The program is only read, never started.
- **Remembers.** The theme, the zoom of text and the background of pictures stay for the next file.
- **Light, dark and contrast themes**, following the Windows settings, or always light or dark if you choose so
  in the right-click menu.

## Install

Needs 64-bit Windows 10 or 11 on an Intel or AMD processor. No administrator rights.

1. Download `previewer-x64.zip` from [Releases](../../releases) and extract it to a folder where it can stay.
2. Double-click `register.cmd`.
3. Select a file in Explorer and press `Alt+P`.

The programs are not signed, so Windows may ask for confirmation.

**Update:** run `unregister.cmd`, replace the files, run `register.cmd`. **Remove or move:** run
`unregister.cmd` first; it restores the previews you had before. If files are in use, close the preview
pane and end `prevhost.exe` in Task Manager; for thumbnails, close the folder windows.

## Compared with PowerToys

What the [PowerToys documentation](https://learn.microsoft.com/windows/powertoys/file-explorer) and source code
said in December 2026:

| | Previewer | PowerToys |
|---|---|---|
| PlantUML and Mermaid diagrams | Drawn, also in Markdown | Not mentioned |
| Search, outline, switch to the source | Yes | Not mentioned |
| Properties of `.exe` and `.dll`, bytes of binary files | Yes | Not mentioned |
| DDS, TGA, PSD images | Yes | Not mentioned |
| Drawn with | Direct2D, native C++ | WebView2 for Markdown |
| Source code | The languages below | More than 150 file extensions |
| Local images in Markdown | Only embedded ones | Yes, if turned on |
| PDF, G-code, STL | No | Yes (STL: thumbnails only) |

Both can be installed. For the files that Previewer should show, turn off the previews of PowerToys in its
settings, as they replace those of other programs.

## Supported files

| Format | Extensions |
|---|---|
| Markdown (GitHub flavour) | `.md` `.markdown` `.mdown` `.mkd` |
| SVG | `.svg` |
| Diagrams: PlantUML, Mermaid (prototype) | `.puml` `.plantuml` `.pu` `.iuml` `.wsd`, `.mmd` `.mermaid`, and code blocks in Markdown |
| Images that Windows does not show well | `.dds` `.tga` `.psd` `.psb` `.qoi` |
| Tables | `.csv` `.tsv` |
| C, C++ | `.c` `.h` `.cpp` `.cc` `.cxx` `.hpp` `.hh` `.hxx` `.inl` `.ipp` `.ixx` `.cppm` |
| C# | `.cs` `.csx` |
| Java, Go, Rust | `.java` `.go` `.rs` |
| JavaScript | `.js` `.mjs` `.cjs` `.jsx` |
| TypeScript | `.ts` `.mts` `.cts` `.tsx` |
| Python | `.py` `.pyw` `.pyi` |
| SQL | `.sql` |
| CSS | `.css` |
| JSON | `.json` `.jsonc` `.json5` `.geojson` `.jsonl` `.ndjson` |
| XML | `.xml` `.xsd` `.xsl` `.xslt` `.xaml` `.csproj` `.vcxproj` `.props` `.targets` `.config` `.resx` |
| YAML, TOML | `.yaml` `.yml` `.toml` |
| INI | `.ini` `.cfg` `.conf` `.properties` `.editorconfig` |
| Shell, PowerShell, batch | `.sh` `.bash` `.zsh` `.ps1` `.psm1` `.psd1` `.bat` `.cmd` |
| CMake | `CMakeLists.txt` `.cmake` |
| Make, Docker | `Makefile` `GNUmakefile` `.mk` `.mak`, `Dockerfile` `Containerfile` `.dockerfile` |
| Settings and lists of tools | `.gitignore` `.gitattributes` `.dockerignore` `CODEOWNERS` `.env` `.npmrc` `.gitconfig` `.bashrc` `.clang-format` `.prettierrc` and more |
| Any other name without an extension | `LICENSE`, `README` and so on. The first line of a script, such as `#!/bin/bash`, tells its language |
| Extensions that no program has claimed | As text, or as what the content is |
| Plain text | `.txt` `.text` `.log` |
| Windows programs: properties, imports and exports | `.exe` `.dll` |
| Binary, as hexadecimal numbers | `.bin` `.dat`, and any of the above, if it is not text |

A binary file with one of these extensions that is really a program or a DDS, TGA, PSD or QOI image is shown
as what it is, so a `.dat` file can show a picture. TGA images are only recognised if they end with the
signature of TGA 2.0. A `.bin` or `.dat` file that contains text is shown as text.

Files like `.env` can contain passwords. The preview shows them as soon as the file is selected, so take care when
others see your screen.

`.html` and `.htm` are left to Windows, which shows the rendered page.

## Keys

Click in the preview first, so that it gets the keys. Right-click for a menu of these commands.

| Key | Action |
|---|---|
| Arrows, Page Up/Down, Space, Home, End | Scroll |
| `Ctrl` + wheel, `Ctrl` + `+` / `-` / `0` | Zoom |
| `Shift` + wheel | Scroll sideways |
| Mouse drag, double-click, `Shift` + click, `Ctrl` + `A` | Select text |
| `Ctrl` + `C`, `Ctrl` + `Insert` | Copy |
| `Ctrl` + `F` | Search; `Enter` or `F3` for the next match, with `Shift` for the previous one |
| `Esc` | Close the search box, or clear the selection |
| `S` | Markdown, SVG, tables, JSON written on one line: switch between the formatted view and the source. Images, programs: show the bytes |
| `O` | Markdown, code, programs: list the headings, classes and functions, to jump to them |
| `B` | SVG, images: light or dark background |
| `T` | Light or dark theme. To follow Windows again: right-click, Theme of Windows |

## Known limits

- Recent Windows updates block the preview of files marked as downloaded from the internet, for every
  previewer. To allow one you trust: right-click, Properties, Unblock. You may have to sign in again.
- Images linked from Markdown are not shown, only embedded `data:` ones: Explorer gives a
  previewer the file's content, not its folder.
- Diagrams: sequence, class, state, component and use case diagrams of PlantUML, and sequence diagrams, flowcharts,
  class and state diagrams of Mermaid. All others, and diagrams with a statement that is not known, are shown as
  their source with the reason. Colours and styles are ignored. Files named by `!include` are never opened: the
  rest is drawn with a remark. If one document has very many or very large diagrams, only the first ones are drawn.
- SVG: the CSS `font:` shorthand, filters and scripts are not supported. Drawings that need more than
  5 seconds or 768 MB show their source. Text in a drawing cannot be selected; press `S` for the source.
- DDS: the largest level of the first texture is shown. PSD: the finished picture that Photoshop saves with
  "Maximize compatibility", not the single layers; Lab colours and 32-bit channels are not supported.
- Embedded images can be PNG, JPEG or GIF with up to 8192 pixels on a side. The alternative text is shown until
  an image is ready, and in place of an image that cannot be shown.
- Markdown with more than 500,000 blocks and table cells, or with nothing to show, is shown as source. So are
  tables with more than 16,384 columns.
- Images can have up to 100 million pixels and 256 MB, for a thumbnail 64 MB.
- Programs: a digital signature is mentioned, but not verified. Up to 10,000 imported and 10,000 exported
  functions are listed. At most 16 MB of a program are read; a note says if something is missing because of that.
- Of a binary file, the first megabyte is shown.
- `.ts` is also a video format. Video files get a short notice instead of a preview.

## Build it yourself

Needs Visual Studio 2022 with the "Desktop development with C++" workload.

    scripts\build.cmd             build, test and copy to dist\
    scripts\build.cmd -Package    also make build\previewer-x64.zip
    scripts\register.cmd          turn on the version in dist\
    scripts\unregister.cmd        turn it off

Set the environment variable `PREVIEWER_BUILD_DIR` to keep build files in another folder than `build\`.

To see a preview without installing it:

    dist\preview_host.exe samples\demo.md
    dist\preview_host.exe samples\sample.svg --dark --png picture.png

`preview_host` loads the DLL as Explorer does; run it without arguments for all options.

## What is in this repository, and why

Everything that Previewer is built and tested from is here. The build downloads nothing and reads no files from
other folders; only Visual Studio and Windows are needed.

| Folder | What it is | Why it is here |
|---|---|---|
| `src\` | The code of Previewer | [ARCHITECTURE.md](ARCHITECTURE.md) describes its parts |
| `third_party\` | md4c, lunasvg, plutovg and bcdec: only the sources that the build needs | Everybody builds the same, checked versions. Some contain fixes that the originals do not have yet; [third_party/README.md](third_party/README.md) lists versions, licences and changes |
| `tests\` | The automatic tests | They run with each build |
| `tests\diagrams\` | PlantUML and Mermaid examples, written for this project | They use many statements at once: input for the fuzzer, and for looking at the pictures |
| `samples\` | One file for each kind of preview | To try Previewer, and as input for the fuzzers |
| `tools\preview_host.cpp` | Shows a preview without Explorer | For trying, pictures and the search for leaks |
| `tools\draw_preview.cpp` | Draws whole previews into PNG files without a window | To compare the pictures of two versions; also works while the computer is locked |
| `tools\markdown_speed.cpp` | Reads difficult Markdown in two sizes | Finds small files that would take very long |
| `tools\fuzz\` | Four fuzzers: Markdown, diagrams, SVG, images | Previewer opens files that nobody has checked. The fuzzers try damaged files and look for memory errors, in the libraries too |
| `scripts\` | Build, register, run the fuzzers | Each `.ps1` that is started by hand has a `.cmd` for a double-click |
| `docs\` | Pictures for this page, and the architecture as a list of requirements | |

    scripts\fuzz.cmd                 build the fuzzers and run them for a minute
    scripts\fuzz.cmd -Seconds 3600   the same for an hour

`draw_preview.exe` and `markdown_speed.exe` are in the build folder, `build\release\`; they are not installed.

[ARCHITECTURE.md](ARCHITECTURE.md) shows how the program is built and how to add a format,
[AGENTS.md](AGENTS.md) has the rules for changes.

## License

[MIT](LICENSE). Previewer contains [md4c, lunasvg, plutovg and bcdec](third_party/README.md); their licence
texts are in the `licenses` folder of each build.
