include(FetchContent)

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG        v1.15.2
  GIT_SHALLOW    TRUE
)

set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
include(GoogleTest)

add_executable(conserv_tests
  codec/test_base64.cpp
  codec/test_hex.cpp
  crypto/test_hmac.cpp
  crypto/test_md5.cpp
  crypto/test_pbkdf2.cpp
  crypto/test_sha256.cpp
  crypto/test_sha512.cpp
#  db/pg/test_pg.cpp
  http/test_body_stream.cpp
  http/test_headers.cpp
  http/test_query.cpp
  http/test_url.cpp
  io/test_buffered_stream.cpp
  io/test_file_stream.cpp
  io/test_generator_stream.cpp
  io/test_ip_address.cpp
  io/test_tcp.cpp
  io/test_timeout_stream.cpp
  ioc/test_container.cpp
  jwt/test_jwt.cpp
  log/test_log.cpp
  schema/test_json.cpp
  schema/test_schema_edge_cases.cpp
  schema/test_schema_recursion.cpp
  schema/test_schema_validation.cpp
  schema/test_value.cpp
  schema/test_yaml_and_dto.cpp
  test_event_loop.cpp
  test_generator.cpp
  test_intrusive_list.cpp
  test_queue.cpp
  test_semaphore.cpp
  test_sleep.cpp
  test_thread_pool_executor.cpp
  test_uuid.cpp
  test_with_stop_token.cpp
  test_with_timeout.cpp
)

if(CONSERV_WITH_SQLITE)
  target_sources(conserv_tests
    PRIVATE
      db/sqlite/test_sqlite.cpp
      schema/test_schema_sqlite.cpp
  )
endif()

if(CONSERV_WITH_TLS)
  target_sources(conserv_tests
    PRIVATE
      tls/test_tls.cpp
  )
endif()

target_link_libraries(conserv_tests
  PRIVATE
  conserv::conserv
  GTest::gtest_main
)

target_include_directories(conserv_tests
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(conserv_tests
  PRIVATE
  ${CONSERV_WARNING_FLAGS}
)

gtest_discover_tests(conserv_tests)