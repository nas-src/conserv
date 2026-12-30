#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.http;
#include "test_support.hpp"

using namespace conserv;
using namespace conserv::io;
using namespace conserv::http;

namespace {

class mock_read_stream : public read_stream {
public:
  explicit mock_read_stream(std::string_view data, std::size_t max_chunk_size = std::string_view::npos)
    : data_(data)
    , max_chunk_size_(max_chunk_size) {
  }

  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (offset_ >= data_.size() || buffer.empty()) {
      co_return 0;
    }

    const std::size_t remaining = data_.size() - offset_;
    const std::size_t to_copy = std::min({remaining, buffer.size(), max_chunk_size_});
    std::memcpy(buffer.data(), data_.data() + offset_, to_copy);
    offset_ += to_copy;
    co_return to_copy;
  }

private:
  std::string data_;
  std::size_t offset_ = 0;
  std::size_t max_chunk_size_;
};

class mock_write_stream : public write_stream {
public:
  explicit mock_write_stream(std::size_t max_chunk_size = std::string_view::npos)
    : max_chunk_size_(max_chunk_size) {
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    if (buffer.empty()) {
      co_return 0;
    }

    const std::size_t to_write = std::min(buffer.size(), max_chunk_size_);
    written_.append(reinterpret_cast<const char*>(buffer.data()), to_write);
    co_return to_write;
  }

  const std::string& written() const noexcept { return written_; }

private:
  std::string written_;
  std::size_t max_chunk_size_;
};

std::span<const std::byte> as_const_bytes(std::string_view s) {
  return std::as_bytes(std::span{s.data(), s.size()});
}

awaitable<std::string> read_all_text(read_stream& stream, std::size_t chunk_buf_size = 16) {
  std::string out;
  std::vector<std::byte> buf(chunk_buf_size);

  while (true) {
    const std::size_t n = co_await stream.read(buf);
    if (n == 0) {
      break;
    }
    out.append(reinterpret_cast<const char*>(buf.data()), n);
  }
  co_return out;
}

} // namespace

TEST(body_stream_test, empty_read_stream_immediately_eof) {
  empty_read_stream stream;
  EXPECT_TRUE(stream.eof());

  run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 16> buf{};
    EXPECT_EQ(co_await stream.read(buf), 0);
    EXPECT_TRUE(stream.eof());
  }());
}


TEST(body_stream_test, empty_write_stream_discards_data) {
  empty_write_stream stream;

  run_sync([&]() -> awaitable<void> {
    const auto payload = as_const_bytes("ignored payload");
    EXPECT_EQ(co_await stream.write(payload), payload.size());
  }());
}


TEST(body_stream_test, fixed_read_stream_isolates_body_and_preserves_keep_alive_tail) {
  const std::string wire = "Hello, HTTP!GET /next HTTP/1.1\r\n";
  mock_read_stream raw(wire, 5);
  buffered_read_stream reader(raw, 64);

  fixed_read_stream body(reader, 12);
  EXPECT_FALSE(body.eof());

  run_sync([&]() -> awaitable<void> {
    const std::string content = co_await read_all_text(body, 4);
    EXPECT_EQ(content, "Hello, HTTP!");
    EXPECT_TRUE(body.eof());

    std::array<std::byte, 8> extra{};
    EXPECT_EQ(co_await body.read(extra), 0);

    std::string_view next_req = co_await reader.read_until("\r\n");
    EXPECT_EQ(next_req, "GET /next HTTP/1.1\r\n");
  }());
}


TEST(body_stream_test, fixed_read_stream_throws_on_unexpected_eof) {
  mock_read_stream raw("short", 10);
  buffered_read_stream reader(raw, 64);
  fixed_read_stream body(reader, 10);

  EXPECT_THROW(
    run_sync([&]() -> awaitable<void> {
      co_await read_all_text(body);
    }()),
    conserv::system_error
  );
}


TEST(body_stream_test, chunked_read_stream_with_extensions_trailers_and_keep_alive) {
  const std::string wire =
    "5;ext=1\r\nHello\r\n"
    "7 ;name=\"val\"\r\n, world\r\n"
    "1\r\n!\r\n"
    "0;final=true\r\n"
    "Expires: Wed, 21 Oct 2026 07:28:00 GMT\r\n"
    "X-Checksum: abc123\r\n"
    "\r\n"
    "DELETE /item HTTP/1.1\r\n";

  mock_read_stream raw(wire, 3);
  buffered_read_stream reader(raw, 128);
  chunked_read_stream body(reader);

  EXPECT_FALSE(body.eof());

  run_sync([&]() -> awaitable<void> {
    const std::string decoded = co_await read_all_text(body, 4);
    EXPECT_EQ(decoded, "Hello, world!");
    EXPECT_TRUE(body.eof());

    std::array<std::byte, 4> extra{};
    EXPECT_EQ(co_await body.read(extra), 0);

    std::string_view next_req = co_await reader.read_until("\r\n");
    EXPECT_EQ(next_req, "DELETE /item HTTP/1.1\r\n");
  }());
}


TEST(body_stream_test, chunked_read_stream_invalid_formats_throw) {
  {
    mock_read_stream raw("ZZ\r\ndata\r\n0\r\n\r\n");
    buffered_read_stream reader(raw, 64);
    chunked_read_stream body(reader);

    EXPECT_THROW(
      run_sync([&]() -> awaitable<void> { co_await read_all_text(body); }()),
      conserv::system_error
    );
  }

  {
    mock_read_stream raw("4\r\nWikiXX0\r\n\r\n");
    buffered_read_stream reader(raw, 64);
    chunked_read_stream body(reader);

    EXPECT_THROW(
      run_sync([&]() -> awaitable<void> { co_await read_all_text(body); }()),
      conserv::system_error
    );
  }

  {
    mock_read_stream raw("10\r\npartial");
    buffered_read_stream reader(raw, 64);
    chunked_read_stream body(reader);

    EXPECT_THROW(
      run_sync([&]() -> awaitable<void> { co_await read_all_text(body); }()),
      conserv::system_error
    );
  }
}


TEST(body_stream_test, fixed_write_stream_tracks_completion_and_enforces_limit) {
  mock_write_stream raw;
  buffered_write_stream writer(raw, 64);
  fixed_write_stream body(writer, 10);

  EXPECT_FALSE(body.is_complete());

  run_sync([&]() -> awaitable<void> {
    co_await body.write_all(as_const_bytes("12345"));
    EXPECT_FALSE(body.is_complete());

    EXPECT_THROW(
      co_await body.write(as_const_bytes("678901")),
      conserv::system_error
    );

    co_await body.write_all(as_const_bytes("67890"));
    EXPECT_TRUE(body.is_complete());

    co_await writer.flush();
    EXPECT_EQ(raw.written(), "1234567890");
  }());
}


TEST(body_stream_test, chunked_write_stream_encoding_and_finish) {
  mock_write_stream raw;
  buffered_write_stream writer(raw, 64);
  chunked_write_stream body(writer);

  run_sync([&]() -> awaitable<void> {
    EXPECT_EQ(co_await body.write(std::span<const std::byte>{}), 0);

    co_await body.write_all(as_const_bytes("First chunk"));
    co_await body.write_all(as_const_bytes("Second"));
    co_await body.finish();

    co_await body.finish();

    EXPECT_THROW(
      co_await body.write(as_const_bytes("late")),
      conserv::system_error
    );

    EXPECT_EQ(
      raw.written(),
      "b\r\nFirst chunk\r\n"
      "6\r\nSecond\r\n"
      "0\r\n\r\n"
    );
  }());
}


TEST(body_stream_test, chunked_write_to_chunked_read_round_trip) {
  mock_write_stream wire_out;
  buffered_write_stream writer(wire_out, 32);
  chunked_write_stream chunk_writer(writer);

  const std::vector<std::string_view> parts = {
    "Line 1: {",
    "\"status\": \"ok\", ",
    "\"items\": [1, 2, 3, 4, 5]",
    "}"
  };

  run_sync([&]() -> awaitable<void> {
    for (auto part : parts) {
      co_await chunk_writer.write_all(as_const_bytes(part));
    }
    co_await chunk_writer.finish();
  }());

  mock_read_stream wire_in(wire_out.written(), 4);
  buffered_read_stream reader(wire_in, 32);
  chunked_read_stream chunk_reader(reader);

  const std::string result = run_sync(read_all_text(chunk_reader, 5));
  EXPECT_EQ(result, R"(Line 1: {"status": "ok", "items": [1, 2, 3, 4, 5]})");
  EXPECT_TRUE(chunk_reader.eof());
}


TEST(body_stream_test, fixed_read_stream_move_semantics) {
  mock_read_stream raw("Hello", 10);
  buffered_read_stream reader(raw, 16);
  fixed_read_stream body(reader, 5);

  fixed_read_stream moved(std::move(body));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await body.read(buf);
  }()), conserv::logic_error);

  fixed_read_stream target(reader, 1);
  target = std::move(moved);
  EXPECT_EQ(run_sync(read_all_text(target, 2)), "Hello");
  EXPECT_TRUE(target.eof());
}


TEST(body_stream_test, bounded_read_stream_move_semantics) {
  mock_read_stream raw("abcdef", 10);
  buffered_read_stream reader(raw, 16);
  bounded_read_stream body(reader, 4);

  bounded_read_stream moved(std::move(body));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await body.read(buf);
  }()), conserv::logic_error);

  bounded_read_stream target(reader, 0);
  target = std::move(moved);
  run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 4> buf{};
    EXPECT_EQ(co_await target.read(buf), 4u);
  }());
  EXPECT_EQ(target.bytes_read(), 4u);
}


TEST(body_stream_test, chunked_read_stream_move_semantics) {
  mock_read_stream raw("2\r\nHi\r\n0\r\n\r\n", 4);
  buffered_read_stream reader(raw, 16);
  chunked_read_stream body(reader);

  chunked_read_stream moved(std::move(body));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await body.read(buf);
  }()), conserv::logic_error);

  chunked_read_stream target(reader);
  target = std::move(moved);
  EXPECT_EQ(run_sync(read_all_text(target, 2)), "Hi");
  EXPECT_TRUE(target.eof());
}


TEST(body_stream_test, fixed_write_stream_move_semantics) {
  mock_write_stream raw;
  buffered_write_stream writer(raw, 16);
  fixed_write_stream body(writer, 3);

  fixed_write_stream moved(std::move(body));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await body.write(as_const_bytes("a"));
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await body.flush();
  }()), conserv::logic_error);

  fixed_write_stream target(writer, 1);
  target = std::move(moved);
  run_sync([&]() -> awaitable<void> {
    co_await target.write_all(as_const_bytes("abc"));
    co_await target.flush();
  }());
  EXPECT_TRUE(target.is_complete());
  EXPECT_EQ(raw.written(), "abc");
}


TEST(body_stream_test, chunked_write_stream_move_semantics) {
  mock_write_stream raw;
  buffered_write_stream writer(raw, 16);
  chunked_write_stream body(writer);

  chunked_write_stream moved(std::move(body));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await body.write(as_const_bytes("Hi"));
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await body.finish();
  }()), conserv::logic_error);

  chunked_write_stream target(writer);
  target = std::move(moved);
  run_sync([&]() -> awaitable<void> {
    co_await target.write_all(as_const_bytes("Hi"));
    co_await target.finish();
  }());
  EXPECT_EQ(raw.written(), "2\r\nHi\r\n0\r\n\r\n");
}
