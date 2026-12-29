add_library(conserv)
add_library(conserv::conserv ALIAS conserv)

target_sources(conserv
  PUBLIC
    FILE_SET CXX_MODULES
    FILES
      conserv/amqp/amqp.cppm
      conserv/amqp/channel.cppm
      conserv/amqp/connection.cppm
      conserv/amqp/error.cppm
      conserv/amqp/types.cppm
      conserv/codec/base64.cppm
      conserv/codec/codec.cppm
      conserv/codec/hex.cppm
      conserv/crypto/crypto.cppm
      conserv/crypto/hmac.cppm
      conserv/crypto/md5.cppm
      conserv/crypto/pbkdf2.cppm
      conserv/crypto/sha256.cppm
      conserv/crypto/sha512.cppm
      conserv/db/pg/array.cppm
      conserv/db/pg/connection.cppm
      conserv/db/pg/pg.cppm
      conserv/db/pg/pool.cppm
      conserv/db/pg/range.cppm
      conserv/db/pg/transaction.cppm
      conserv/db/pg/wire.cppm
      conserv/db/db.cppm
      conserv/db/error.cppm
      conserv/db/query_ops.cppm
      conserv/db/row.cppm
      conserv/db/type_codec.cppm
      conserv/db/value.cppm
      conserv/http/server/access_logger.cppm
      conserv/http/server/from_request.cppm
      conserv/http/server/handler_binder.cppm
      conserv/http/server/into_response.cppm
      conserv/http/server/json.cppm
      conserv/http/server/listener.cppm
      conserv/http/server/path_params.cppm
      conserv/http/server/radix_tree.cppm
      conserv/http/server/request_context.cppm
      conserv/http/server/router.cppm
      conserv/http/server/serve_static.cppm
      conserv/http/server/server.cppm
      conserv/http/server/sse.cppm
      conserv/http/body_stream.cppm
      conserv/http/error.cppm
      conserv/http/headers.cppm
      conserv/http/http.cppm
      conserv/http/method.cppm
      conserv/http/query.cppm
      conserv/http/status.cppm
      conserv/http/url.cppm
      conserv/http/version.cppm
      conserv/io/buffered_stream.cppm
      conserv/io/file_stream.cppm
      conserv/io/generator_stream.cppm
      conserv/io/io.cppm
      conserv/io/ip_address.cppm
      conserv/io/stream.cppm
      conserv/io/tcp_listener.cppm
      conserv/io/tcp_stream.cppm
      conserv/io/timeout_stream.cppm
      conserv/ioc/container.cppm
      conserv/jwt/error.cppm
      conserv/jwt/jwt.cppm
      conserv/log/console_sink.cppm
      conserv/log/file_sink.cppm
      conserv/log/level.cppm
      conserv/log/log.cppm
      conserv/log/logger.cppm
      conserv/log/record.cppm
      conserv/log/sink.cppm
      conserv/log/syslog_sink.cppm
      conserv/schema/db.cppm
      conserv/schema/error.cppm
      conserv/schema/json.cppm
      conserv/schema/mapping.cppm
      conserv/schema/schema.cppm
      conserv/schema/validation.cppm
      conserv/schema/value.cppm
      conserv/schema/yaml.cppm
      conserv/awaitable.cppm
      conserv/conserv.cppm
      conserv/error.cppm
      conserv/event_loop.cppm
      conserv/fixed_string.cppm
      conserv/generator.cppm
      conserv/intrusive_list.cppm
      conserv/loop_runner.cppm
      conserv/mutex.cppm
      conserv/queue.cppm
      conserv/scope_exit.cppm
      conserv/semaphore.cppm
      conserv/signal_set.cppm
      conserv/sleep.cppm
      conserv/task.cppm
      conserv/thread_pool_executor.cppm
      conserv/timer_heap.cppm
      conserv/type_traits.cppm
      conserv/uuid.cppm
      conserv/with_stop_token.cppm
      conserv/with_timeout.cppm

  PRIVATE
    FILE_SET private_cxx_modules TYPE CXX_MODULES
    FILES
      conserv/amqp/frame.cppm
      conserv/amqp/state.cppm
      conserv/db/pg/auth.cppm
      conserv/db/pg/connection_impl.cppm

  PRIVATE
    conserv/amqp/channel.cpp
    conserv/amqp/connection.cpp
    conserv/amqp/frame.cpp
    conserv/amqp/state.cpp
    conserv/codec/base64.cpp
    conserv/codec/hex.cpp
    conserv/crypto/md5.cpp
    conserv/crypto/sha256.cpp
    conserv/crypto/sha512.cpp
    conserv/db/pg/auth.cpp
    conserv/db/pg/connection.cpp
    conserv/db/pg/pool.cpp
    conserv/db/pg/transaction.cpp
    conserv/db/pg/wire.cpp
    conserv/db/row.cpp
    conserv/http/server/access_logger.cpp
    conserv/http/server/listener.cpp
    conserv/http/server/path_params.cpp
    conserv/http/server/radix_tree.cpp
    conserv/http/server/request_context.cpp
    conserv/http/server/router.cpp
    conserv/http/server/serve_static.cpp
    conserv/http/server/sse.cpp
    conserv/http/body_stream.cpp
    conserv/http/headers.cpp
    conserv/http/query.cpp
    conserv/http/url.cpp
    conserv/io/buffered_stream.cpp
    conserv/io/file_stream.cpp
    conserv/io/ip_address.cpp
    conserv/io/stream.cpp
    conserv/io/timeout_stream.cpp
    conserv/ioc/container.cpp
    conserv/jwt/jwt.cpp
    conserv/log/console_sink.cpp
    conserv/log/file_sink.cpp
    conserv/log/logger.cpp
    conserv/log/record.cpp
    conserv/log/syslog_sink.cpp
    conserv/schema/db.cpp
    conserv/schema/json.cpp
    conserv/schema/value.cpp
    conserv/schema/yaml.cpp
    conserv/event_loop.cpp
    conserv/loop_runner.cpp
    conserv/semaphore.cpp
    conserv/sleep.cpp
    conserv/thread_pool_executor.cpp
    conserv/timer_heap.cpp
    conserv/uuid.cpp
)

if(CONSERV_WITH_SQLITE)
  target_sources(conserv
    PUBLIC
      FILE_SET CXX_MODULES
      FILES
        conserv/db/sqlite/connection.cppm
        conserv/db/sqlite/pool.cppm
        conserv/db/sqlite/sqlite.cppm
        conserv/db/sqlite/transaction.cppm

    PRIVATE
      FILE_SET private_cxx_modules TYPE CXX_MODULES
      FILES
        conserv/db/sqlite/connection_impl.cppm

    PRIVATE
      conserv/db/sqlite/connection.cpp
      conserv/db/sqlite/pool.cpp
      conserv/db/sqlite/transaction.cpp
  )
  target_link_libraries(conserv PRIVATE SQLite3::SQLite3)
endif()

if(APPLE)
  target_sources(conserv
    PUBLIC
      FILE_SET CXX_MODULES
      FILES
        conserv/event_loop_impl_kqueue.cppm

    PRIVATE
      conserv/event_loop_impl_kqueue.cpp
      conserv/io/tcp_listener_kqueue.cpp
      conserv/io/tcp_stream_kqueue.cpp
      conserv/signal_set_kqueue.cpp
  )
elseif(UNIX)
  target_sources(conserv
    PUBLIC
      FILE_SET CXX_MODULES
      FILES
        conserv/event_loop_impl_epoll.cppm

    PRIVATE
      conserv/event_loop_impl_epoll.cpp
      conserv/io/tcp_listener_epoll.cpp
      conserv/io/tcp_stream_epoll.cpp
      conserv/signal_set_epoll.cpp
  )
elseif(WIN32)
  # ...
endif()


target_compile_options(conserv INTERFACE
  -Wall
  -Wextra
  -Wpedantic
#  -Weverything
  -Wshadow                # Перекрытие переменных в областях видимости
  -Wnon-virtual-dtor      # Классы с виртуальными функциями без виртуального деструктора
  -Wold-style-cast        # Запрет C-style кастов (int)x
  -Wcast-align            # Потенциально опасное приведение указателей с разным выравниванием
  -Wunused                # Любые неиспользуемые сущности
  -Woverloaded-virtual    # Скрытие виртуальных функций базового класса
  -Wconversion            # Неявные преобразования типов с потерей точности/знака
  -Wsign-conversion       # Неявные преобразования между signed и unsigned
  -Wnull-dereference      # Потенциальное разыменование nullptr
  -Wdouble-promotion      # Неявное расширение float до double
  -Wformat=2              # Строгая проверка форматных строк (printf и аналоги)
  -Wimplicit-fallthrough  # Отсутствие [[fallthrough]] или break в switch
)