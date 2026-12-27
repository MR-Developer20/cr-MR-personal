# Same declaration as plugin_event_budget, so the first one wins either way:
# ArduinoJson 7.4.2 as pinned in platformio.ini, headers only.
FetchContent_Declare(arduinojson GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git GIT_TAG v7.4.2
                     SOURCE_SUBDIR no-build)
FetchContent_MakeAvailable(arduinojson)

# Real AES and SHA-256 so the fixtures decrypt as on the device (ESP-IDF 5 ships mbedtls 3.6).
# Only the needed sources are compiled; mbedtls' own build is skipped.
FetchContent_Declare(mbedtls GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git GIT_TAG v3.6.2
                     GIT_SHALLOW TRUE GIT_SUBMODULES "" SOURCE_SUBDIR no-build)
FetchContent_MakeAvailable(mbedtls)
add_library(jwpub_mbedcrypto STATIC
  ${mbedtls_SOURCE_DIR}/library/aes.c
  ${mbedtls_SOURCE_DIR}/library/aesce.c
  ${mbedtls_SOURCE_DIR}/library/aesni.c
  ${mbedtls_SOURCE_DIR}/library/platform_util.c
  ${mbedtls_SOURCE_DIR}/library/sha256.c
)
target_include_directories(jwpub_mbedcrypto SYSTEM PUBLIC ${mbedtls_SOURCE_DIR}/include)
target_include_directories(jwpub_mbedcrypto PRIVATE ${mbedtls_SOURCE_DIR}/library)

add_executable(JwpubTest
  JwpubTest.cpp
  JwpubDatedTest.cpp
  JwpubBibleTest.cpp
  ${REPO_ROOT}/lib/Jwpub/BibleBooks.cpp
  ${REPO_ROOT}/lib/Jwpub/Jwpub.cpp
  ${REPO_ROOT}/lib/Jwpub/JwpubHtmlSimplifier.cpp
  ${REPO_ROOT}/lib/Jwpub/JwpubCrypto.cpp
  ${REPO_ROOT}/lib/Jwpub/JwpubManifest.cpp
  ${REPO_ROOT}/lib/MiniSqlite/MiniSqlite.cpp
  ${REPO_ROOT}/lib/ZipFile/ZipFile.cpp
  ${REPO_ROOT}/lib/miniz/src/InflateStream.cpp
  ${REPO_ROOT}/lib/miniz/src/miniz_impl.c
  ${REPO_ROOT}/lib/Memory/BuildScratch.cpp
  ${REPO_ROOT}/lib/hal/HalMemory.cpp
)
target_include_directories(JwpubTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/Jwpub
  ${REPO_ROOT}/lib/MiniSqlite
  ${REPO_ROOT}/lib/ZipFile
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/hal
  ${REPO_ROOT}/lib/miniz/src
)
target_include_directories(JwpubTest SYSTEM PRIVATE ${arduinojson_SOURCE_DIR}/src)
target_compile_definitions(JwpubTest PRIVATE JWPUB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(JwpubTest PRIVATE crosspoint_test_common jwpub_mbedcrypto GTest::gtest_main)
gtest_discover_tests(JwpubTest)
