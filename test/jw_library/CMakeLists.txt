# Same declaration as ../jwpub, so ArduinoJson is fetched once.
FetchContent_Declare(arduinojson GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git GIT_TAG v7.4.2
                     SOURCE_SUBDIR no-build)
FetchContent_MakeAvailable(arduinojson)
add_executable(JwLibraryTest
  JwLibraryTest.cpp
  ${REPO_ROOT}/lib/JwLibrary/JwCatalog.cpp
  ${REPO_ROOT}/lib/JwLibrary/JwTransfer.cpp
  ${REPO_ROOT}/lib/Jwpub/JwpubHtmlSplit.cpp
)

target_include_directories(JwLibraryTest PRIVATE
  ${REPO_ROOT}/lib/JwLibrary
  ${REPO_ROOT}/lib/Jwpub
)
target_include_directories(JwLibraryTest SYSTEM PRIVATE ${arduinojson_SOURCE_DIR}/src)

target_link_libraries(JwLibraryTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(JwLibraryTest)
