# every .cpp of this directory is a part of the tests (the test cases, and the
# helpers they use); a new file needs nothing here
file(GLOB MAPTILE_TEST_SOURCES CONFIGURE_DEPENDS *.cpp)
add_executable(maptile_tests ${MAPTILE_TEST_SOURCES})
target_link_libraries(maptile_tests PRIVATE maptile_svg maptile_soft)
# src/ for the tests of what is internal to the library (the JSON reader)
target_include_directories(maptile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                                                 ${PROJECT_SOURCE_DIR}/src)
# the tests that read gzip need to know whether the library can
if(MAPTILE_WITH_ZLIB AND ZLIB_FOUND)
  target_compile_definitions(maptile_tests PRIVATE MAPTILE_TEST_WITH_ZLIB=1)
endif()
# the tests that write an MBTiles file of their own use sqlite3 themselves
if(MAPTILE_WITH_SQLITE AND SQLite3_FOUND)
  target_link_libraries(maptile_tests PRIVATE SQLite::SQLite3)
  target_compile_definitions(maptile_tests PRIVATE MAPTILE_TEST_WITH_SQLITE=1)
endif()
# the command-line tools are run by the tests (tests/test_tools.cpp): they are
# built before the tests, and the tests are told where they are
get_property(MAPTILE_TOOLS GLOBAL PROPERTY MAPTILE_TOOL_TARGETS)
if(MAPTILE_TOOLS)
  add_dependencies(maptile_tests ${MAPTILE_TOOLS})
  list(GET MAPTILE_TOOLS 0 MAPTILE_FIRST_TOOL)
  target_compile_definitions(
    maptile_tests
    PRIVATE MAPTILE_TOOLS_DIR="$<TARGET_FILE_DIR:${MAPTILE_FIRST_TOOL}>")
endif()
target_compile_options(
  maptile_tests PRIVATE -Wall -Wextra $<$<BOOL:${MAPTILE_WERROR}>:-Werror>)
# The tests of damaged tiles (the suites damaged-*,
# tests/test_mvt_equivalence.cpp) take most of the time, so each is a test of
# its own: ctest -j runs them in parallel with the rest
add_test(
  NAME maptile_tests
  COMMAND maptile_tests --test-suite-exclude=damaged-*
  WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
foreach(suite damaged-cut damaged-bytes damaged-counts)
  add_test(
    NAME maptile_tests_${suite}
    COMMAND maptile_tests --test-suite=${suite}
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endforeach()
