#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
#include "test_support.hpp"

using namespace conserv;
using namespace conserv::io;

namespace {

// Мок потока чтения, отдающий данные порциями (чанками) заданного размера
class mock_read_stream : public read_stream {
public:
  explicit mock_read_stream(std::string_view data, std::size_t max_chunk_size = std::string_view::npos)
    : data_(data)
    , max_chunk_size_(max_chunk_size) {
  }

  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    ++read_calls_;
    if (offset_ >= data_.size() || buffer.empty()) {
      co_return 0;
    }

    const std::size_t remaining = data_.size() - offset_;
    const std::size_t to_copy = std::min({remaining, buffer.size(), max_chunk_size_});
    std::memcpy(buffer.data(), data_.data() + offset_, to_copy);
    offset_ += to_copy;
    co_return to_copy;
  }

  std::size_t read_calls() const noexcept {
    return read_calls_;
  }

private:
  std::string data_;
  std::size_t offset_ = 0;
  std::size_t max_chunk_size_;
  std::size_t read_calls_ = 0;
};

// Мок потока записи с имитацией частичной записи
class mock_write_stream : public write_stream {
public:
  explicit mock_write_stream(std::size_t max_chunk_size = std::string_view::npos)
    : max_chunk_size_(max_chunk_size) {
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    ++write_calls_;
    if (buffer.empty()) {
      co_return 0;
    }

    const std::size_t to_write = std::min(buffer.size(), max_chunk_size_);
    const auto* ptr = reinterpret_cast<const char*>(buffer.data());
    written_.append(ptr, to_write);
    co_return to_write;
  }

  const std::string& written() const noexcept {
    return written_;
  }

  std::size_t write_calls() const noexcept {
    return write_calls_;
  }

private:
  std::string written_;
  std::size_t max_chunk_size_;
  std::size_t write_calls_ = 0;
};

std::span<std::byte> as_writable_bytes(std::string& s) {
  return std::as_writable_bytes(std::span{s.data(), s.size()});
}

std::span<const std::byte> as_const_bytes(std::string_view s) {
  return std::as_bytes(std::span{s.data(), s.size()});
}

} // namespace

TEST(buffered_read_stream_test, basic_read_and_buffering) {
  mock_read_stream inner("hello world", 1024);
  buffered_read_stream reader(inner, 64);

  run_sync([&]() -> awaitable<void> {
    std::string part1(5, '\0');
    EXPECT_EQ(co_await reader.read(as_writable_bytes(part1)), 5);
    EXPECT_EQ(part1, "hello");
    // Весь ввод должен был считаться за один системный вызов
    EXPECT_EQ(inner.read_calls(), 1);
    EXPECT_EQ(reader.available(), 6);

    std::string part2(6, '\0');
    EXPECT_EQ(co_await reader.read(as_writable_bytes(part2)), 6);
    EXPECT_EQ(part2, " world");
    EXPECT_EQ(inner.read_calls(), 1);
    EXPECT_EQ(reader.available(), 0);

    // Проверка EOF
    std::array<std::byte, 4> eof_buf{};
    EXPECT_EQ(co_await reader.read(eof_buf), 0);
  }());
}


TEST(buffered_read_stream_test, read_until_split_delimiter_and_keep_alive_tail) {
  // Читаем по 3 байта за раз, чтобы разделитель "\r\n\r\n" гарантированно разорвался между чанками
  const std::string raw_stream =
    "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n"
    "POST /next HTTP/1.1\r\n";

  mock_read_stream inner(raw_stream, 3);
  buffered_read_stream reader(inner, 128);

  run_sync([&]() -> awaitable<void> {
    std::string_view head = co_await reader.read_until("\r\n\r\n");
    EXPECT_EQ(head, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");

    // Освобождаем прочитанный заголовок; хвост следующего запроса должен остаться в буфере
    reader.consume(head.size());
    EXPECT_GT(reader.available(), 0);

    std::string_view next_line = co_await reader.read_until("\r\n");
    EXPECT_EQ(next_line, "POST /next HTTP/1.1\r\n");
    reader.consume(next_line.size());
    EXPECT_EQ(reader.available(), 0);
  }());
}


TEST(buffered_read_stream_test, compact_on_partial_consume_and_fill) {
  // Маленький буфер (8 байт) для проверки сдвига данных (compact)
  mock_read_stream inner("1234567890abcdef", 4);
  buffered_read_stream reader(inner, 8);

  run_sync([&]() -> awaitable<void> {
    EXPECT_EQ(co_await reader.fill(), 4); // "1234"
    EXPECT_EQ(co_await reader.fill(), 4); // "12345678" (буфер полон)

    reader.consume(5); // Осталось "678" в хвосте буфера (head_=5, tail_=8)
    EXPECT_EQ(reader.available(), 3);

    // Следующий fill() должен вызвать compact() и дочитать 4 байта ("67890ab")
    EXPECT_EQ(co_await reader.fill(), 4);
    EXPECT_EQ(reader.available(), 7);

    std::string out(7, '\0');
    EXPECT_EQ(co_await reader.read(as_writable_bytes(out)), 7);
    EXPECT_EQ(out, "67890ab");
  }());
}


TEST(buffered_read_stream_test, read_until_grows_buffer_beyond_capacity) {
  const std::string raw =
    "GET / HTTP/1.1\r\nHost: example.com\r\nX-Long: "
    + std::string(200, 'a')
    + "\r\n\r\n";

  mock_read_stream inner(raw, 7);
  buffered_read_stream reader(inner, 16);

  run_sync([&]() -> awaitable<void> {
    const auto head = co_await reader.read_until("\r\n\r\n", 1024);
    const std::string_view text{
      reinterpret_cast<const char*>(head.data()),
      head.size()
    };
    EXPECT_EQ(text, raw);
    reader.consume(head.size());
    EXPECT_EQ(reader.available(), 0u);
  }());
}


TEST(buffered_read_stream_test, read_until_exceeds_max_bytes_throws) {
  mock_read_stream inner("Header-Without-End: very-long-value", 5);
  buffered_read_stream reader(inner, 64);

  EXPECT_THROW(
    run_sync([&]() -> awaitable<void> {
      co_await reader.read_until("\r\n\r\n", 15);
    }()),
    std::length_error
  );
}


TEST(buffered_read_stream_test, fill_full_buffer_throws) {
  mock_read_stream inner("abcdefghij", 4);
  buffered_read_stream reader(inner, 6);

  EXPECT_THROW(
    run_sync([&]() -> awaitable<void> {
      co_await reader.fill(); // 4 байта
      co_await reader.fill(); // ещё 2 байта -> буфер 6/6 полон
      co_await reader.fill(); // нет места для сдвига -> std::length_error
    }()),
    std::length_error
  );
}


TEST(buffered_read_stream_test, eof_before_delimiter_returns_empty) {
  mock_read_stream inner("GET / HTTP/1.1\r\nHost: example.com", 10);
  buffered_read_stream reader(inner, 64);

  run_sync([&]() -> awaitable<void> {
    std::string_view res = co_await reader.read_until("\r\n\r\n");
    EXPECT_TRUE(res.empty());
    // Неполные данные остаются в буфере доступными для диагностики
    EXPECT_EQ(reader.available(), 33);
  }());
}


TEST(buffered_read_stream_test, large_read_bypasses_buffer) {
  mock_read_stream inner("0123456789abcdef", 16);
  buffered_read_stream reader(inner, 8);

  run_sync([&]() -> awaitable<void> {
    std::string out(16, '\0');
    EXPECT_EQ(co_await reader.read(as_writable_bytes(out)), 16);
    EXPECT_EQ(out, "0123456789abcdef");
    EXPECT_EQ(inner.read_calls(), 1);
  }());
}


TEST(buffered_write_stream_test, batches_small_writes_until_flush) {
  mock_write_stream inner;
  buffered_write_stream writer(inner, 16);

  run_sync([&]() -> awaitable<void> {
    co_await writer.write_all(as_const_bytes("HTTP/1.1 "));
    co_await writer.write_all(as_const_bytes("200 OK"));
    // 15 байт < 16 байт: в inner ещё ничего не ушло
    EXPECT_EQ(inner.write_calls(), 0);
    EXPECT_EQ(writer.pending(), 15);

    co_await writer.flush();
    EXPECT_EQ(inner.write_calls(), 1);
    EXPECT_EQ(writer.pending(), 0);
    EXPECT_EQ(inner.written(), "HTTP/1.1 200 OK");
  }());
}


TEST(buffered_write_stream_test, auto_flushes_on_overflow_and_bypasses_large_payload) {
  mock_write_stream inner;
  buffered_write_stream writer(inner, 8);

  run_sync([&]() -> awaitable<void> {
    // 1. Кладём 5 байт в буфер
    co_await writer.write_all(as_const_bytes("12345"));
    EXPECT_EQ(inner.write_calls(), 0);

    // 2. Пишем ещё 15 байт: 3 байта добьют буфер (flush #1),
    //    оставшиеся 12 байт >= 8 пойдут напрямую (bypass #2)
    co_await writer.write_all(as_const_bytes("67890abcdefghij"));
    EXPECT_EQ(inner.write_calls(), 2);
    EXPECT_EQ(writer.pending(), 0);
    EXPECT_EQ(inner.written(), "1234567890abcdefghij");
  }());
}


TEST(buffered_write_stream_test, handles_partial_writes_from_inner_stream) {
  // Нижележащий сокет принимает максимум по 3 байта за вызов
  mock_write_stream inner(3);
  buffered_write_stream writer(inner, 10);

  run_sync([&]() -> awaitable<void> {
    co_await writer.write_all(as_const_bytes("hello world!"));
    co_await writer.flush();
    EXPECT_EQ(inner.written(), "hello world!");
    EXPECT_EQ(inner.write_calls(), 4); // 12 байт по 3 байта за раз
  }());
}


TEST(buffered_read_stream_test, detached_and_moved_from_state_throws) {
  buffered_read_stream empty;
  std::array<std::byte, 4> buf{};

  run_sync([&]() -> awaitable<void> {
    EXPECT_THROW((void)empty.buffered(), conserv::logic_error);
    EXPECT_THROW((void)empty.available(), conserv::logic_error);
    EXPECT_THROW(empty.consume(0), conserv::logic_error);
    EXPECT_THROW(co_await empty.fill(), conserv::logic_error);
    EXPECT_THROW(co_await empty.read(buf), conserv::logic_error);
    EXPECT_THROW(co_await empty.read_until("\r\n"), conserv::logic_error);
  }());

  mock_read_stream inner("abcdef", 1024);
  buffered_read_stream reader(inner, 8);

  run_sync([&]() -> awaitable<void> {
    EXPECT_EQ(co_await reader.fill(), 6u);
    EXPECT_EQ(reader.available(), 6u);

    buffered_read_stream moved(std::move(reader));
    EXPECT_THROW((void)reader.available(), conserv::logic_error);
    EXPECT_THROW((void)reader.buffered(), conserv::logic_error);
    EXPECT_THROW(reader.consume(1), conserv::logic_error);
    EXPECT_THROW(co_await reader.read(buf), conserv::logic_error);

    EXPECT_EQ(moved.available(), 6u);
    std::string out(6, '\0');
    EXPECT_EQ(co_await moved.read(as_writable_bytes(out)), 6u);
    EXPECT_EQ(out, "abcdef");

    buffered_read_stream target;
    target = std::move(moved);
    EXPECT_THROW((void)moved.available(), conserv::logic_error);
    EXPECT_EQ(co_await target.read(buf), 0u);
  }());
}


TEST(buffered_write_stream_test, detached_and_moved_from_state_throws) {
  buffered_write_stream empty;
  std::array<std::byte, 4> buf{};
  const auto payload = as_const_bytes("abc");

  run_sync([&]() -> awaitable<void> {
    EXPECT_THROW((void)empty.pending(), conserv::logic_error);
    EXPECT_THROW(co_await empty.flush(), conserv::logic_error);
    EXPECT_THROW(co_await empty.write(buf), conserv::logic_error);
  }());

  mock_write_stream inner;
  buffered_write_stream writer(inner, 16);

  run_sync([&]() -> awaitable<void> {
    co_await writer.write_all(payload);
    EXPECT_EQ(writer.pending(), 3u);

    buffered_write_stream moved(std::move(writer));
    EXPECT_THROW((void)writer.pending(), conserv::logic_error);
    EXPECT_THROW(co_await writer.write(payload), conserv::logic_error);
    EXPECT_THROW(co_await writer.flush(), conserv::logic_error);

    EXPECT_EQ(moved.pending(), 3u);
    co_await moved.flush();
    EXPECT_EQ(inner.written(), "abc");

    buffered_write_stream target;
    target = std::move(moved);
    EXPECT_THROW((void)moved.pending(), conserv::logic_error);
    co_await target.write_all(as_const_bytes("def"));
    EXPECT_EQ(target.pending(), 3u);
    co_await target.flush();
    EXPECT_EQ(inner.written(), "abcdef");
  }());
}
