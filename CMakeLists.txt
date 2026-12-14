cmake_minimum_required(VERSION 3.14)
project(
  maptile
  VERSION 0.1.0
  LANGUAGES C CXX)

# The library is written in C++11 (the compiler of a small device is often not
# newer), and the tests are built in it too, so that a C++14 feature in either
# is a failed build
set(MAPTILE_CXX_STANDARD
    11
    CACHE STRING "The C++ standard to build with (11, 14, 17, ...)")
set(CMAKE_CXX_STANDARD ${MAPTILE_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

# Only the core library is built when maptile is used as a subproject
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(MAPTILE_TOP_LEVEL ON)
else()
  set(MAPTILE_TOP_LEVEL OFF)
endif()

option(MAPTILE_WITH_ZLIB "Read gzip-compressed tiles (needs zlib)" ON)
option(MAPTILE_WITH_SQLITE "Read MBTiles files (needs sqlite3)" ON)
option(MAPTILE_BUILD_SVG "Build the SVG backend and the maptile-svg tool"
       ${MAPTILE_TOP_LEVEL})
option(MAPTILE_BUILD_LVGL
       "Build the LVGL backend (needs an lvgl target from the parent project)"
       OFF)
option(MAPTILE_BUILD_SOFT
       "Build the software canvas (no dependencies) and its bench_tile tool" ON)
option(MAPTILE_BUILD_TESTS "Build the unit tests" ${MAPTILE_TOP_LEVEL})
option(MAPTILE_WERROR "Treat warnings as errors" OFF)
option(MAPTILE_SANITIZE
       "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

option(MAPTILE_COVERAGE
       "Count the lines that the tests run (gcc, for tools/check.sh coverage)"
       OFF)
if(MAPTILE_COVERAGE)
  # atomic: the threads of BitmapPool run the same lines, and counters that are
  # not atomic go wrong (gcc bug 68080: negative counts)
  add_compile_options(--coverage -fprofile-update=atomic -O0 -g)
  add_link_options(--coverage)
endif()
if(MAPTILE_SANITIZE)
  add_compile_options(-fsanitize=address,undefined
                      -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# The files of a library are the ones in its directory: a new file is built by
# the next configure, and CONFIGURE_DEPENDS makes the build itself notice a file
# that was added or removed, so that no list has to be kept
file(GLOB MAPTILE_SOURCES CONFIGURE_DEPENDS src/*.c src/*.cpp)
add_library(maptile STATIC ${MAPTILE_SOURCES})
add_library(maptile::maptile ALIAS maptile)
find_package(Threads REQUIRED)
target_include_directories(
  maptile PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_options(maptile PRIVATE -Wall -Wextra
                                       $<$<BOOL:${MAPTILE_WERROR}>:-Werror>)
set_target_properties(maptile PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(maptile PUBLIC Threads::Threads)

if(MAPTILE_WITH_ZLIB)
  find_package(ZLIB)
  if(ZLIB_FOUND)
    target_link_libraries(maptile PRIVATE ZLIB::ZLIB)
    target_compile_definitions(maptile PRIVATE MAPTILE_WITH_ZLIB=1)
  else()
    message(STATUS "maptile: zlib not found, gzip tiles are not supported")
  endif()
endif()
if(MAPTILE_WITH_SQLITE)
  find_package(SQLite3)
  if(SQLite3_FOUND)
    target_link_libraries(maptile PRIVATE SQLite::SQLite3)
    target_compile_definitions(maptile PRIVATE MAPTILE_WITH_SQLITE=1)
  else()
    message(STATUS "maptile: sqlite3 not found, MBTiles are not supported")
  endif()
endif()

if(MAPTILE_BUILD_SVG)
  file(GLOB MAPTILE_SVG_SOURCES CONFIGURE_DEPENDS backends/svg/*.cpp)
  add_library(maptile_svg STATIC ${MAPTILE_SVG_SOURCES})
  target_include_directories(maptile_svg
                             PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/backends/svg)
  target_link_libraries(maptile_svg PUBLIC maptile)
endif()

if(MAPTILE_BUILD_SOFT)
  file(GLOB MAPTILE_SOFT_SOURCES CONFIGURE_DEPENDS backends/soft/*.cpp)
  add_library(maptile_soft STATIC ${MAPTILE_SOFT_SOURCES})
  target_include_directories(maptile_soft
                             PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/backends/soft)
  target_link_libraries(maptile_soft PUBLIC maptile)
  # -O3 for the rasteriser, except in a build that measures the coverage:
  # optimised code has lines that the counters cannot tell apart
  target_compile_options(
    maptile_soft
    PRIVATE -Wall -Wextra $<$<NOT:$<BOOL:${MAPTILE_COVERAGE}>>:-O3>
            $<$<BOOL:${MAPTILE_WERROR}>:-Werror>)
  set_target_properties(maptile_soft PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
if(MAPTILE_BUILD_LVGL)
  file(GLOB MAPTILE_LVGL_SOURCES CONFIGURE_DEPENDS backends/lvgl/*.cpp)
  add_library(maptile_lvgl STATIC ${MAPTILE_LVGL_SOURCES})
  target_include_directories(maptile_lvgl
                             PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/backends/lvgl)
  target_link_libraries(maptile_lvgl PUBLIC maptile lvgl)
endif()

# The command-line tools: one program for each tools/*.cpp, linked with every
# library that was built. A tool that includes the header of a backend that is
# not built is left out. The program has the name of its file (maptile_svg.cpp
# is maptile-svg); the target is tool_ and the name, since maptile_svg is the
# library of the SVG backend.
if(MAPTILE_TOP_LEVEL)
  file(GLOB MAPTILE_TOOL_SOURCES CONFIGURE_DEPENDS tools/*.cpp)
  foreach(source ${MAPTILE_TOOL_SOURCES})
    get_filename_component(name ${source} NAME_WE)
    file(READ ${source} text)
    if(text MATCHES "svg_canvas\\.h" AND NOT TARGET maptile_svg)
      continue()
    endif()
    if(text MATCHES "(soft_canvas|bitmap_pool|pixel_blit)\\.h" AND NOT TARGET
                                                                   maptile_soft)
      continue()
    endif()
    add_executable(tool_${name} ${source})
    set_property(GLOBAL APPEND PROPERTY MAPTILE_TOOL_TARGETS tool_${name})
    target_link_libraries(tool_${name} PRIVATE maptile)
    foreach(backend maptile_svg maptile_soft)
      if(TARGET ${backend})
        target_link_libraries(tool_${name} PRIVATE ${backend})
      endif()
    endforeach()
    string(REGEX REPLACE "^maptile_" "maptile-" program ${name})
    set_target_properties(tool_${name} PROPERTIES OUTPUT_NAME ${program})
  endforeach()
endif()
if(MAPTILE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
