# Previewer architecture

This document describes the software parts of Previewer, their interfaces, and their dependencies. Previewer requirements (SWFN-154) and Supported formats (SPEC-690) contain the requirements.

The product has two programs. Windows loads `previewer.dll` in a host process with low rights. The DLL starts `previewer_svg.exe` for each picture. The repository contains a short version of this document in `ARCHITECTURE.md`.

This page is an export of SPEC-699 from Edireq. Change it there, not here. `architecture-spec.json` is the same
content as a package that Edireq can import.

## Dependencies

```mermaid
flowchart TD
    SWCOMP51[Preview handler module]
    SWCOMP52[Registration module]
    SWCOMP53[Thumbnail module]
    SWCOMP54[Format list]
    SWCOMP55[Document views]
    SWCOMP56[Picture process control]
    SWCOMP57[Window module]
    SWCOMP58[Page]
    SWCOMP59[Command list]
    SWCOMP60[Search module]
    SWCOMP61[File reading]
    SWCOMP62[Graphics module]
    SWCOMP63[Language module]
    SWCOMP64[Picture worker program]
    SWCOMP65[Preview host tool]
    SWCOMP51 --> SWCOMP54
    SWCOMP51 --> SWCOMP57
    SWCOMP51 --> SWCOMP61
    SWCOMP51 --> SWCOMP62
    SWCOMP52 --> SWCOMP54
    SWCOMP53 --> SWCOMP54
    SWCOMP53 --> SWCOMP56
    SWCOMP53 --> SWCOMP61
    SWCOMP54 --> SWCOMP55
    SWCOMP54 --> SWCOMP61
    SWCOMP54 --> SWCOMP63
    SWCOMP55 --> SWCOMP56
    SWCOMP55 --> SWCOMP62
    SWCOMP55 --> SWCOMP63
    SWCOMP56 --> SWCOMP64
    SWCOMP57 --> SWCOMP58
    SWCOMP57 --> SWCOMP59
    SWCOMP57 --> SWCOMP60
    SWCOMP57 --> SWCOMP62
    SWCOMP65 --> SWCOMP51
```

## Layers

The DLL has five layers. Each layer uses only the layers below it.

| Layer | Content |
| --- | --- |
| `shell` | COM classes, registration, thumbnails |
| `formats` | Description of each format, selection of the format |
| `views` | Views for text, documents, tables, pictures, and bytes |
| `core` | Window, pages, commands, search, drawing, file reading |
| `highlight` | Languages, lexers, outlines, brackets |

The `worker` folder is a separate program. The DLL and the worker share only `worker/picture_channel.h`.

## Preview sequence

1. Windows creates the COM class for the file type and supplies a stream.
2. Previewer selects the format from the file name.
3. Each binary format examines the content. If one recognizes a file that is not text, Previewer uses that format.
4. The format reads the necessary data from the stream and returns a function that makes the view.
5. The window calls this function immediately, or when the fonts are loaded.
6. The window does the layout in short steps and draws the view.

Previewer uses the stream only in steps 2 to 4. During a stream call, Windows can call Previewer and close the preview.

## Windows integration

### Preview handler module (SWCOMP-51)

Implements the preview handler classes. It connects the stream, the format, and the window.

**Contract**

- No exception leaves a COM method. `guarded()` changes it to an error code.
- It reads the stream only while it opens the preview.
- If the file cannot be read, it shows a message.

**Source files**

- `src/shell/preview_handler.*`
- `src/shell/class_ids.h`
- `src/shell/dll_main.cpp`

**Relations**

- Depends on: [Format list](#format-list-swcomp-54), [Window module](#window-module-swcomp-57), [File reading](#file-reading-swcomp-61), [Graphics module](#graphics-module-swcomp-62)
- Interface: [Windows preview interfaces](#windows-preview-interfaces-swint-2)

### Windows preview interfaces (SWINT-2)

COM interfaces that Windows calls: a stream for the file, a window area, and the commands to show and unload the preview. `DllRegisterServer` and `DllUnregisterServer` change the registration.

**Relations**

- Part of: [Preview handler module](#preview-handler-module-swcomp-51)

### Registration module (SWCOMP-52)

Writes and removes the registry entries for previews and thumbnails. It gets the name extensions from the list of formats. When it removes an entry, it restores the previous one.

**Source files**

- `src/shell/registration.*`

**Relations**

- Depends on: [Format list](#format-list-swcomp-54)
- Uses: [Format description](#format-description-swint-3)

### Thumbnail module (SWCOMP-53)

Implements the thumbnail provider. It uses only formats that specify a type of thumbnail.

**Contract**

- It reads a maximum of 64 MiB, or the limit of the format if that is less.
- The picture worker reads the picture.

**Source files**

- `src/shell/thumbnail_provider.*`
- `src/views/thumbnail.*`

**Relations**

- Depends on: [Format list](#format-list-swcomp-54), [Picture process control](#picture-process-control-swcomp-56), [File reading](#file-reading-swcomp-61)

## Formats

### Format list (SWCOMP-54)

Contains one description for each format and selects the format for a file. Registration, previews, and thumbnails use this list.

**Contract**

- Two formats do not have the same name extension.
- A text file always keeps the format of its name.
- There is always a view. Content that a format cannot show gives the source or the bytes.

To add a format, add its file and its entry in `formats.cpp`.

**Source files**

- `src/formats/format.h`
- `src/formats/formats.cpp`
- `src/formats/open_content.*`
- `src/formats/*_format.cpp`

**Relations**

- Depends on: [Document views](#document-views-swcomp-55), [File reading](#file-reading-swcomp-61), [Language module](#language-module-swcomp-63)
- Uses: [Byte source interface](#byte-source-interface-swint-5)
- Interface: [Format description](#format-description-swint-3)

### Format description (SWINT-3)

`struct Format` contains all data about one format:

- `file_names`: name extensions and full names, with their language
- `max_bytes`: maximum size that is read from the start of the file
- `open`: reads the file and returns a function that makes the view
- `recognize`: finds the format from the content, for binary formats
- `thumbnail`: type of picture for the worker, if there are thumbnails
- `needs_fonts`: whether the view must wait for the fonts

**Relations**

- Part of: [Format list](#format-list-swcomp-54)

## Views

### Document views (SWCOMP-55)

Contains the views for source text, Markdown, tables, pictures, program properties, bytes, and messages, and the readers for their content.

**Source files**

- `src/views`

**Relations**

- Depends on: [Picture process control](#picture-process-control-swcomp-56), [Graphics module](#graphics-module-swcomp-62), [Language module](#language-module-swcomp-63)
- Uses: [Document view interface](#document-view-interface-swint-4)

### Picture process control (SWCOMP-56)

Starts the picture worker for one picture and enforces its limits.

**Contract**

- The limits are 5 seconds for each request and 768 MiB of memory.
- It stops a worker that fails or exceeds a limit. The view then shows the source or the bytes.
- It does not trust the data from the worker.

**Source files**

- `src/views/picture_process.*`

**Relations**

- Depends on: [Picture worker program](#picture-worker-program-swcomp-64)
- Uses: [Picture channel](#picture-channel-swint-6)

## Core

### Window module (SWCOMP-57)

Owns the window and the drawing device. It changes Windows messages into changes of the page.

**Contract**

- It does the layout of long documents in steps of a few milliseconds.
- It makes the source view only when the user requests it.
- After a menu closes, it checks that the preview still exists.

**Source files**

- `src/core/preview_window.*`: display
- `src/core/preview_input.cpp`: keyboard, mouse, and commands
- `src/core/outline_panel.*`
- `src/core/settings.*`

**Relations**

- Depends on: [Page](#page-swcomp-58), [Command list](#command-list-swcomp-59), [Search module](#search-module-swcomp-60), [Graphics module](#graphics-module-swcomp-62)
- Interface: [Document view interface](#document-view-interface-swint-4)

### Document view interface (SWINT-4)

`class DocumentView` is the interface between the window and a view. A view does the layout, draws, supplies its text for selection and search, and supplies the links and the outline. Positions are in device-independent pixels at zoom 1. A view has no access to the window.

**Source files**

- `src/core/document_view.h`

**Relations**

- Part of: [Window module](#window-module-swcomp-57)

### Page (SWCOMP-58)

Contains a view and its position, zoom, and selection. It operates without a window, so tests can use it directly.

**Contract**

- The position is always in the document and on a full pixel.
- A change of the zoom keeps the point below the pointer in its place.

**Source files**

- `src/core/page.*`

**Relations**

- Uses: [Document view interface](#document-view-interface-swint-4)

### Command list (SWCOMP-59)

Contains the commands, their keys, and the context menu in two tables. The window does the actions.

**Source files**

- `src/core/commands.*`

### Search module (SWCOMP-60)

Finds text without a difference between uppercase and lowercase letters. It keeps the matches and gives the next and previous match. The search box only edits the text.

**Source files**

- `src/core/text_search.*`
- `src/core/search_bar.*`

### File reading (SWCOMP-61)

Reads the stream from Windows and changes bytes to text.

**Contract**

- It does not trust the size that the stream reports.
- If a stream cannot change its position, it makes a copy of a maximum of 256 MiB in memory.

**Source files**

- `src/core/byte_source.*`
- `src/core/stream_source.*`
- `src/core/text_decode.*`

**Relations**

- Interface: [Byte source interface](#byte-source-interface-swint-5)

### Byte source interface (SWINT-5)

`class ByteSource` gives the size of a file and reads bytes at a position. All formats read files through this interface. `read_start()` reads the start of a file up to a limit and tells if there is more data.

**Relations**

- Part of: [File reading](#file-reading-swcomp-61)

### Graphics module (SWCOMP-62)

Shares the Direct2D and DirectWrite objects between all previews in the process and supplies the theme colors.

**Contract**

- It loads the fonts on a separate thread.
- Drawing uses software. A graphics device adds approximately 100 ms to the first preview.

**Source files**

- `src/core/graphics.*`
- `src/core/theme.*`

## Languages

### Language module (SWCOMP-63)

Contains the languages with their name extensions, and finds syntax elements, definitions, and matching brackets. It uses no other part of Previewer.

**Source files**

- `src/highlight`

## Picture worker

### Picture worker program (SWCOMP-64)

`previewer_svg.exe` reads and draws one SVG file or image. Only this program contains the parsers for pictures.

**Contract**

- It has no access to the window system.
- It ends when the preview closes.
- It gets the content of the file from shared memory and does not open the file.

**Source files**

- `src/worker`
- `third_party/lunasvg`
- `third_party/bcdec`

**Relations**

- Interface: [Picture channel](#picture-channel-swint-6)

### Picture channel (SWINT-6)

Shared memory and two events between the DLL and the worker. The requests are `load` and `render`. The worker writes the size of the picture and the pixels.

**Source files**

- `src/worker/picture_channel.h`

**Relations**

- Part of: [Picture worker program](#picture-worker-program-swcomp-64)

## Development tools

### Preview host tool (SWCOMP-65)

`preview_host.exe` loads the DLL without registration. It shows a preview, saves it as a picture, and can use the low rights of the Windows host.

**Source files**

- `tools/preview_host.cpp`

**Relations**

- Depends on: [Preview handler module](#preview-handler-module-swcomp-51)
