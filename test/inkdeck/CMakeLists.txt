# InkDeck (the secondary firmware in inkdeck/): editor, layout, Markdown and
# timer logic, plus a render pass over every screen through FreeInkUI's
# framebuffer target. Notes.cpp runs on the in-memory card in stubs/.
set(INKDECK_LIB ${REPO_ROOT}/inkdeck/lib/InkDeck/src)
set(FREEINK_UI ${REPO_ROOT}/freeink-sdk/libs/ui/FreeInkUI)

add_executable(InkDeckTest
  InkDeckTest.cpp
  NotesTest.cpp
  ${REPO_ROOT}/inkdeck/src/Notes.cpp
  ${INKDECK_LIB}/TextBuffer.cpp
  ${INKDECK_LIB}/TextLayout.cpp
  ${INKDECK_LIB}/Markdown.cpp
  ${INKDECK_LIB}/NameField.cpp
  ${INKDECK_LIB}/Editor.cpp
  ${INKDECK_LIB}/Timer.cpp
  ${INKDECK_LIB}/Views.cpp
  ${FREEINK_UI}/src/FreeInkUI.cpp
)

target_include_directories(InkDeckTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/inkdeck/src
  ${INKDECK_LIB}
  ${FREEINK_UI}/include
)

target_link_libraries(InkDeckTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(InkDeckTest)
