cmake_minimum_required(VERSION 3.25)
project(previewer VERSION 0.1.0 LANGUAGES C CXX RC)

option(PREVIEWER_ANALYZE "Run MSVC code analysis with the C++ Core Guidelines rules" OFF)
option(PREVIEWER_FUZZ "Build the fuzzers with AddressSanitizer" OFF)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Previewer needs MSVC targeting x64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static runtime: prevhost.exe then needs no redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /guard:cf)
add_link_options(/guard:cf /PDBALTPATH:%_PDB% $<$<CONFIG:RelWithDebInfo>:/OPT:REF> $<$<CONFIG:RelWithDebInfo>:/OPT:ICF> $<$<CONFIG:RelWithDebInfo>:/INCREMENTAL:NO>)

# The release build is optimized as a whole when it is linked, and inlines more than the /Ob1 that CMake asks for.
# No /arch: processors without AVX2 are supported. No /fp:fast: damaged files lead to infinite numbers, which are checked.
if(PREVIEWER_FUZZ)
    add_compile_options(/fsanitize=address /fsanitize=fuzzer)
else()
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
endif()
foreach(language IN ITEMS C CXX)
    string(REPLACE "/Ob1" "/Ob3" CMAKE_${language}_FLAGS_RELWITHDEBINFO "${CMAKE_${language}_FLAGS_RELWITHDEBINFO}")
endforeach()
add_compile_options($<$<AND:$<CONFIG:RelWithDebInfo>,$<COMPILE_LANGUAGE:C,CXX>>:/Gw>)

# --- third party -----------------------------------------------------------
add_library(md4c STATIC third_party/md4c/md4c.c third_party/md4c/entity.c)
target_include_directories(md4c SYSTEM PUBLIC third_party/md4c)
target_compile_definitions(md4c PUBLIC MD4C_USE_UTF16 UNICODE _UNICODE)
target_compile_options(md4c PRIVATE /W0)

file(GLOB lunasvg_sources CONFIGURE_DEPENDS
    third_party/lunasvg/source/*.cpp third_party/lunasvg/plutovg/source/*.c)
add_library(lunasvg STATIC ${lunasvg_sources})
target_include_directories(lunasvg SYSTEM
    PUBLIC third_party/lunasvg/include
    PRIVATE third_party/lunasvg/source third_party/lunasvg/plutovg/include third_party/lunasvg/plutovg/source)
target_compile_definitions(lunasvg
    PUBLIC LUNASVG_BUILD_STATIC
    PRIVATE LUNASVG_BUILD PLUTOVG_BUILD PLUTOVG_BUILD_STATIC _CRT_SECURE_NO_WARNINGS
            LUNASVG_DISABLE_LOAD_SYSTEM_FONTS
            # Untrusted SVGs must not open files or UNC paths.
            LUNASVG_DISABLE_EXTERNAL_RESOURCES
            # Embedded images: only the usual formats, and the size limit Markdown images have.
            STBI_ONLY_PNG STBI_ONLY_JPEG STBI_ONLY_GIF STBI_MAX_DIMENSIONS=8192)
target_compile_options(lunasvg PRIVATE /W0 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)

# --- shared options for our code -------------------------------------------
add_library(previewer_options INTERFACE)
target_compile_options(previewer_options INTERFACE /W4 /WX /permissive- /EHsc /Zc:__cplusplus /Zc:preprocessor /external:W0)
target_compile_definitions(previewer_options INTERFACE
    UNICODE _UNICODE NOMINMAX STRICT WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00)
if(PREVIEWER_ANALYZE)
    target_compile_options(previewer_options INTERFACE
        /analyze /analyze:external- /analyze:plugin EspXEngine.dll /WX-)
endif()

# --- previewer -------------------------------------------------------------
add_library(previewer_core STATIC
    src/core/byte_source.cpp
    src/core/commands.cpp
    src/core/desktop.cpp
    src/core/graphics.cpp
    src/core/outline_panel.cpp
    src/core/page.cpp
    src/core/preview_input.cpp
    src/core/preview_window.cpp
    src/core/search_bar.cpp
    src/core/settings.cpp
    src/core/stream_source.cpp
    src/core/text_decode.cpp
    src/core/text_search.cpp
    src/core/theme.cpp
    src/core/theme_watcher.cpp
    src/diagram/diagram.cpp
    src/diagram/diagram_text.cpp
    src/diagram/drawing.cpp
    src/diagram/flowchart_reader.cpp
    src/diagram/graph_builder.cpp
    src/diagram/graph_layout.cpp
    src/diagram/graph_reader.cpp
    src/diagram/layered_layout.cpp
    src/diagram/sequence_layout.cpp
    src/diagram/sequence_reader.cpp
    src/formats/diagram_format.cpp
    src/formats/formats.cpp
    src/formats/image_format.cpp
    src/formats/markdown_format.cpp
    src/formats/open_content.cpp
    src/formats/program_format.cpp
    src/formats/source_format.cpp
    src/formats/svg_format.cpp
    src/formats/table_format.cpp
    src/highlight/build_lexers.cpp
    src/highlight/clike_lexer.cpp
    src/highlight/css_color.cpp
    src/highlight/css_lexer.cpp
    src/highlight/data_lexers.cpp
    src/highlight/diagram_lexer.cpp
    src/highlight/html_lexer.cpp
    src/highlight/language.cpp
    src/highlight/lexer.cpp
    src/highlight/markdown_lexer.cpp
    src/highlight/outline.cpp
    src/highlight/script_lexers.cpp
    src/views/diagram_picture.cpp
    src/views/diagram_view.cpp
    src/views/hex_view.cpp
    src/views/highlights.cpp
    src/views/embedded_images.cpp
    src/views/json_format.cpp
    src/views/markdown_document.cpp
    src/views/markdown_view.cpp
    src/views/message_view.cpp
    src/views/picture_process.cpp
    src/views/picture_view.cpp
    src/views/program_file.cpp
    src/views/program_view.cpp
    src/views/table_document.cpp
    src/views/table_view.cpp
    src/views/text_view.cpp
    src/views/thumbnail.cpp)
target_include_directories(previewer_core PUBLIC src)
target_link_libraries(previewer_core
    PUBLIC previewer_options
    PRIVATE md4c d2d1 dwrite crypt32 shell32 user32 gdi32 uxtheme ole32 advapi32 comctl32)

# SVG files and images are read and drawn in a process of their own. It must not use user32 or gdi32:
# it runs without access to the window system.
add_executable(previewer_svg
    src/worker/image_decoder.cpp
    src/worker/image_scaler.cpp
    src/worker/picture_worker.cpp
    src/worker/svg_guard.cpp
    src/worker/web_image.cpp)
target_include_directories(previewer_svg PRIVATE src)
target_include_directories(previewer_svg SYSTEM PRIVATE third_party/bcdec third_party/lunasvg/plutovg/include)
target_compile_definitions(previewer_svg PRIVATE PLUTOVG_BUILD_STATIC)
target_link_libraries(previewer_svg PRIVATE previewer_options lunasvg)
target_link_options(previewer_svg PRIVATE /STACK:8388608)

add_library(previewer SHARED
    src/shell/dll_main.cpp
    src/shell/preview_handler.cpp
    src/shell/registration.cpp
    src/shell/thumbnail_provider.cpp
    src/shell/previewer.def
    src/shell/previewer.rc)
target_link_libraries(previewer PRIVATE previewer_core ole32 advapi32 shell32 user32)

add_executable(preview_host tools/preview_host.cpp)
target_link_libraries(preview_host PRIVATE previewer_core ole32 user32 gdi32 shlwapi shell32 windowscodecs psapi advapi32)
add_dependencies(preview_host previewer previewer_svg)

# Tools for development, not installed.
add_executable(draw_preview tools/draw_preview.cpp)
target_link_libraries(draw_preview PRIVATE previewer_core ole32 windowscodecs)
add_dependencies(draw_preview previewer_svg)
add_executable(markdown_speed tools/markdown_speed.cpp)
target_link_libraries(markdown_speed PRIVATE previewer_core)

if(PREVIEWER_FUZZ)
    add_custom_target(fuzzers)
    get_filename_component(compiler_folder "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(name IN ITEMS markdown diagram svg image)
        add_executable(fuzz_${name} tools/fuzz/fuzz_${name}.cpp)
        target_include_directories(fuzz_${name} PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(fuzz_${name} PRIVATE previewer_options)
        add_dependencies(fuzzers fuzz_${name})
    endforeach()
    target_link_libraries(fuzz_markdown PRIVATE previewer_core)
    target_link_libraries(fuzz_diagram PRIVATE previewer_core)
    target_sources(fuzz_svg PRIVATE src/worker/svg_guard.cpp)
    target_link_libraries(fuzz_svg PRIVATE lunasvg)
    target_sources(fuzz_image PRIVATE src/worker/image_decoder.cpp src/worker/web_image.cpp)
    target_include_directories(fuzz_image SYSTEM PRIVATE third_party/bcdec third_party/lunasvg/plutovg/include)
    target_compile_definitions(fuzz_image PRIVATE PLUTOVG_BUILD_STATIC)
    target_link_libraries(fuzz_image PRIVATE lunasvg)
    # The programs need the sanitizer of the compiler next to them.
    add_custom_command(TARGET fuzzers POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${compiler_folder}/clang_rt.asan_dynamic-x86_64.dll" "${CMAKE_BINARY_DIR}")
endif()

include(CTest)
set(test_areas core highlight document diagram picture program registration window random)
list(TRANSFORM test_areas REPLACE "(.+)" "tests/\\1_tests.cpp" OUTPUT_VARIABLE test_files)
add_executable(previewer_tests tests/main.cpp tests/test.cpp ${test_files}
    src/shell/preview_handler.cpp src/shell/registration.cpp src/shell/thumbnail_provider.cpp
    src/worker/image_decoder.cpp src/worker/image_scaler.cpp src/worker/svg_guard.cpp)
target_include_directories(previewer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(previewer_tests SYSTEM PRIVATE third_party/bcdec)
add_dependencies(previewer_tests previewer_svg)
target_link_libraries(previewer_tests PRIVATE previewer_core md4c advapi32 shell32 shlwapi ole32 gdi32)
foreach(area IN LISTS test_areas)
    add_test(NAME ${area} COMMAND previewer_tests ${area})
endforeach()
# The picture tests time the first paint and repaints with a real worker process.
set_tests_properties(picture PROPERTIES RUN_SERIAL TRUE)

install(TARGETS previewer previewer_svg RUNTIME DESTINATION .)
install(TARGETS preview_host RUNTIME DESTINATION .)
install(FILES scripts/register.cmd scripts/unregister.cmd scripts/register.ps1 DESTINATION .)

# The licences ask for their text next to the programs.
install(FILES LICENSE DESTINATION licenses RENAME previewer.txt)
install(FILES third_party/md4c/LICENSE.md DESTINATION licenses RENAME md4c.txt)
install(FILES third_party/bcdec/LICENSE DESTINATION licenses RENAME bcdec.txt)
install(FILES third_party/lunasvg/LICENSE DESTINATION licenses RENAME lunasvg.txt)
install(FILES third_party/lunasvg/plutovg/LICENSE DESTINATION licenses RENAME plutovg.txt)
install(FILES third_party/lunasvg/plutovg/source/FTL.TXT DESTINATION licenses RENAME freetype.txt)
