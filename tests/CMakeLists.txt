# every .cpp of this directory is a part of the tests (the test cases, and the
# helpers they use); a new file needs nothing here
file(GLOB MAPTILE_TEST_SOURCES CONFIGURE_DEPENDS *.cpp)
add_executable(maptile_tests ${MAPTILE_TEST_SOURCES})
target_link_libraries(maptile_tests PRIVATE maptile_svg maptile_soft)
target_include_directories(maptile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(
  maptile_tests PRIVATE -Wall -Wextra $<$<BOOL:${MAPTILE_WERROR}>:-Werror>)
add_test(
  NAME maptile_tests
  COMMAND maptile_tests
  WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
