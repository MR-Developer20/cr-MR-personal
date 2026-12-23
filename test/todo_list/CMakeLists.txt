add_executable(TodoListTest
  TodoListTest.cpp
  TodoEditorTest.cpp
  ${REPO_ROOT}/lib/TodoList/TodoList.cpp
  ${REPO_ROOT}/lib/TodoList/TodoEditor.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(TodoListTest PRIVATE
  ${REPO_ROOT}/lib/TodoList
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(TodoListTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TodoListTest)
