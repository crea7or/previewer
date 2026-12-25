# Architecture

How Previewer is built and where to change it. What it does is in [README.md](README.md), the rules for
changes are in [AGENTS.md](AGENTS.md). [docs/architecture-spec.md](docs/architecture-spec.md) describes each part, its
interface and its dependencies.

## Programs

| Program | Runs in | Does |
|---|---|---|
| `previewer.dll` | `prevhost.exe` (previews) or a host of thumbnails, started by Windows with low rights | Reads the file from a stream, shows the document |
| `previewer_svg.exe` | a process of its own for each picture | Reads and draws SVG files and images |
| `preview_host.exe` | the command line | Loads the DLL as Explorer does, for development |

## Layers

    shell       COM classes, registration, thumbnails
      |
    formats     what is known about each format, the choice of the format
      |
    views       what the user sees: text, Markdown, table, diagram, picture, properties, bytes
      |
    diagram     PlantUML and Mermaid: reading, and the places of boxes, arrows and texts
      |
    core        the window, pages, search, commands, drawing, reading of files
      |
    highlight   languages, lexers, outlines, brackets

    worker      the program previewer_svg.exe

A layer uses only the layers below it. `worker` uses none of them. The others know only
`worker/picture_channel.h`, the messages between the DLL and the worker.

## From a file to a picture

1. Explorer creates the class that is registered for the extension and gives it a stream
   (`shell/preview_handler.cpp`).
2. `find_file_type()` looks up the name. A stream without a name gets the format of the class.
3. `StreamSource` makes the stream a `ByteSource`, the only way in which a format reads a file.
4. `open_file()` lets the binary formats look for their signature. If one finds it and the file is not text,
   the file is shown as that format, whatever its name is.
5. `Format::open` reads what it needs, now, and returns a function that makes the view.
6. The window calls this function at once, or as soon as the fonts are loaded if the format needs them.
7. `PreviewWindow` lays the view out in slices of a few milliseconds and paints it.

Step 5 has two parts because reading the stream is a call to Explorer. While it runs, Explorer can call the
DLL and close the preview, so the stream is only used while the preview is being opened. A stream that cannot
go back is copied to memory, but only as far as a format reads, and its size is not known before its end.

## Main types

| Type | Where | Does |
|---|---|---|
| `Format` | `formats/format.h` | Names, size limit, recognition, opening and thumbnail of a format |
| `ByteSource` | `core/byte_source.h` | A file that is read in pieces |
| `DocumentView` | `core/document_view.h` | Lays out, draws and searches one document; knows nothing about windows |
| `Page` | `core/page.h` | A view with its place, zoom and selection |
| `TextSearch` | `core/text_search.h` | The query and its matches |
| `Command` | `core/commands.h` | What the user can do. The keys and the menu come from the tables in `commands.cpp` |
| `PreviewWindow` | `core/preview_window.h` | Turns messages into changes of the page, owns the device |
| `Graphics` | `core/graphics.h` | Direct2D and DirectWrite, shared by all previews of the process |
| `Diagram`, `Drawing` | `diagram/diagram.h`, `diagram/drawing.h` | What a diagram says, the same for both languages, and what is drawn where. `work_of()` limits how much all diagrams of a document can be, as they are laid out on the user interface thread |
| `PictureProcess` | `views/picture_process.h` | Runs the worker for one picture and enforces its limits |
| `EmbeddedImages` | `views/embedded_images.h` | Has the images inside a document read, one worker after the other |

`PreviewWindow` is in two files: `preview_window.cpp` shows the document, `preview_input.cpp` answers the user.

## Rules that shape the code

- **The user interface thread never waits for long.** Explorer waits for it. Fonts are loaded on another
  thread, long texts are laid out in slices, pictures are drawn by the worker and shown when they are ready.
  Opening a picture waits up to 100 ms for it, to avoid a flash of an empty pane; a repaint shows the old
  drawing scaled until the new one is there.
- **Files are not trusted.** Each format has a size limit. The parsers for pictures run only in the worker,
  which has no access to the window system, 5 seconds for each request and 768 MB. What the worker answers
  is not trusted either.
- **There is always something to see.** A damaged file is shown as its source, its bytes or a message. A view that
  cannot be drawn is tried twice, then replaced in the same way.
- **The place in view stays.** A long document is measured around the place that is shown; other heights are
  estimates. When sizes change, `DocumentView::settle()` says where the content is now.
- **The text of a view never changes.** Search results and the selection are offsets into it. A view that cuts long
  texts shows the part with the match (`show_part()`), and captions are in the text of images that are shown.
- **No exception leaves the DLL.** `guarded()` in `core/error.h` turns them into error codes at each entry.
- **Drawing is done in software.** A device of the graphics card takes about 100 ms longer for the first preview.

## Add a format

1. Write its view in `src/views/`, or use one that is there, and declare it in `views/views.h`.
2. Describe the format in `src/formats/NAME_format.cpp`. `open_text()` and `open_bytes()` add the source or
   the bytes as the other view and as the way out for damaged files.
3. Declare it in `format.h`, add it to the list in `formats.cpp` and to `CMakeLists.txt`.
4. Add tests, a file in `samples\` and a line in the README.

Registration, recognition, thumbnails and `preview_host.exe` go through the list and need no change.

**A language** needs less: its extensions in `highlight/language.cpp` and a lexer, or a set of keywords for an
existing one.

**A command** needs an entry in the tables of `commands.cpp` and its action in `PreviewWindow::run()`; if it
is in the menu, also `PreviewWindow::state_of()`.

**A picture format** is read in `src/worker/image_decoder.cpp`, never in the DLL. Images inside documents are read in
`src/worker/web_image.cpp`.

## Tests

`previewer_tests.exe` holds all of them, one file and one ctest entry for each area:

| Area | Covers |
|---|---|
| `diagram` | PlantUML and Mermaid: reading, layout, large and random diagrams |
| `core` | reading, decoding, search, commands, pages |
| `highlight` | lexers, outlines, brackets |
| `document` | names, Markdown, tables, JSON, hex view |
| `picture` | SVG, images, thumbnails, the worker and its limits |
| `program` | programs, recognition by content, damaged programs |
| `registration` | what is written to the registry, in a scratch key |
| `window` | the real window with real messages, on a desktop of its own |
| `random` | random input for the lexers and parsers |

`previewer_tests AREA` runs one of them. `CHECK` reports a failure and goes on; `REQUIRE` ends the area, for what the
next lines depend on. `preview_host FILE --png PICTURE` also says what it shows: a picture, document, source or message.
