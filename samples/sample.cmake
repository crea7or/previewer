# Demo project
cmake_minimum_required(VERSION 3.25)
#[[ A block
    comment ]]
set(sources main.cpp "${CMAKE_SOURCE_DIR}/a b.cpp")
if(MSVC AND NOT (WIN32 OR $ENV{CI}))
    add_library(demo STATIC ${sources})
    target_compile_options(demo PRIVATE $<$<CONFIG:Debug>:/Od> ON)
endif()
message(STATUS [=[raw ]] text]=])
