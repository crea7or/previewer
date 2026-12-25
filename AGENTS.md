# Working on Previewer

Rules for people and coding agents. What the product does is in [README.md](README.md), how it is
built and how to add a format in [ARCHITECTURE.md](ARCHITECTURE.md), the libraries it uses in
[third_party/README.md](third_party/README.md).

## Third-party libraries

Previewer opens files that nobody has checked, inside a Windows process. A library is part of that risk.

- Only free, permissive licences: MIT, Apache, BSD, zlib, public domain. No GPL or LGPL.
- Prefer own code for small formats. Add only the sources the build needs.
- **Test every new library, and every update of one, for bugs, performance and security before it is
  committed:**
  1. **Security.** Read the code that touches file content: sizes, offsets, allocations, recursion, and
     whether it can open files or the network. Check the project's open issues and known vulnerabilities.
     Fuzz it with AddressSanitizer, starting from valid and damaged files: `scripts\fuzz.cmd`. A new library
     gets a fuzzer in `tools\fuzz\`.
  2. **Bugs.** Run the library's own tests. Compare its results with another program or known good files.
  3. **Performance.** Measure time and memory for usual files, for the largest files we accept, and for
     small files made to be expensive.
- Fix what you find in our copy and add a test. Report ordinary bugs upstream with a pull request. Report
  bugs that could run code or damage memory to the owner in private, never in a public issue, pull request
  or commit message.
- Nothing in the repository may need files from outside it: no paths to other folders or drives, no downloads in the
  build. Put what is needed here, if its licence allows it, and say in the README why it is there.
- Record the exact version, the licence, the use and all local changes in `third_party/README.md`, and
  install the licence text from `CMakeLists.txt`.
- Parsers for pictures run only in the worker process, `previewer_svg.exe`, never in the DLL.

## Code

- C++20 following the [C++ Core Guidelines](https://github.com/isocpp/CppCoreGuidelines). Warnings are errors.
- The DLL runs in `prevhost.exe` with low rights on its user interface thread: do not block it, do not let
  exceptions out of COM methods, and give the result of a slow step later instead of waiting.
- Every input has limits on size, time and memory. A damaged file gives the source, a hex view or a
  message, never a crash or an empty window.
- Everything that is known about a format is in its file in `src\formats\`. Nothing else looks at
  extensions or limits of a format. Keep to the layers in ARCHITECTURE.md.
- Give every new format or feature a test, a file in `samples\` where it helps, and a line in the README.

## Build and test

    scripts\build.cmd -NoInstall                   release build and tests
    scripts\build.cmd -NoInstall -Preset debug     the same with debug checks
    dist\preview_host.exe FILE --png picture.png   shows what a preview looks like
    dist\preview_host.exe FILE --stress 100        looks for leaks
    dist\preview_host.exe FILE --low-integrity     runs with the rights it has in Explorer
    scripts\fuzz.cmd                               damaged files, with AddressSanitizer
    build\release\markdown_speed.exe               Markdown that could take very long
    build\release\draw_preview.exe FOLDER FILES    whole previews as pictures, without a window

Both builds must pass before a commit. Set `PREVIEWER_BUILD_DIR` to keep build files elsewhere.

## Commits

One finished change per commit, on `master`. The message is a single lower-case line, without a
description and without co-authors. Push only when the owner asks for it.
