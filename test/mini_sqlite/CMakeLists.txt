add_executable(MiniSqliteTest
  MiniSqliteTest.cpp
  ${REPO_ROOT}/lib/MiniSqlite/MiniSqlite.cpp
)

target_include_directories(MiniSqliteTest PRIVATE
  ../library_builder/stubs
  ${REPO_ROOT}/lib/MiniSqlite
)

target_link_libraries(MiniSqliteTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(MiniSqliteTest)
