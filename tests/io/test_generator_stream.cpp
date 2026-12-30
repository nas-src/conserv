#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
#include "test_support.hpp"

using conserv::awaitable;
using conserv::event_loop;
using conserv::generator;
using conserv::sleep;
using conserv::io::generator_stream;

TEST(generator_stream_test, reads_all_string_chunks_sequentially) {
  auto make_text = []() -> generator<std::string> {
    co_yield "Hello, ";
    co_await sleep(std::chrono::milliseconds{2});
    co_yield "async ";
    co_yield "world!";
  };

  const std::string result = run_sync([&]() -> awaitable<std::string> {
    generator_stream stream(make_text());
    std::string collected;
    std::array<std::byte, 64> buf{};

    while (true) {
      const std::size_t n = co_await stream.read(buf);
      if (n == 0) {
        break;
      }
      collected.append(reinterpret_cast<const char*>(buf.data()), n);
    }

    // Повторные вызовы после EOF должны стабильно возвращать 0
    EXPECT_EQ(co_await stream.read(buf), 0u);
    co_return collected;
  }());

  EXPECT_EQ(result, "Hello, async world!");
}


TEST(generator_stream_test, splits_large_chunks_across_small_read_buffers) {
  auto make_chunks = []() -> generator<std::string> {
    co_yield "0123456789";
    co_yield "ABCDEF";
  };

  const std::string result = run_sync([&]() -> awaitable<std::string> {
    generator_stream stream(make_chunks());
    std::string collected;
    std::array<std::byte, 3> tiny_buf{}; // Читаем по 3 байта за вызов

    while (true) {
      const std::size_t n = co_await stream.read(tiny_buf);
      if (n == 0) {
        break;
      }
      EXPECT_LE(n, tiny_buf.size());
      collected.append(reinterpret_cast<const char*>(tiny_buf.data()), n);
    }

    co_return collected;
  }());

  EXPECT_EQ(result, "0123456789ABCDEF");
}


TEST(generator_stream_test, skips_empty_chunks_without_premature_eof) {
  auto make_sparse = []() -> generator<std::string> {
    co_yield "";
    co_yield "first";
    co_yield "";
    co_yield "";
    co_yield "second";
    co_yield "";
  };

  const std::string result = run_sync([&]() -> awaitable<std::string> {
    generator_stream stream(make_sparse());
    std::string collected;
    std::array<std::byte, 32> buf{};

    while (true) {
      const std::size_t n = co_await stream.read(buf);
      if (n == 0) {
        break;
      }
      collected.append(reinterpret_cast<const char*>(buf.data()), n);
    }

    co_return collected;
  }());

  EXPECT_EQ(result, "firstsecond");
}


TEST(generator_stream_test, works_with_binary_byte_vectors_and_empty_buffer) {
  auto make_bytes = []() -> generator<std::vector<std::byte>> {
    co_yield std::vector<std::byte>{std::byte{0x01}, std::byte{0x02}};
    co_await sleep(std::chrono::milliseconds{2});
    co_yield std::vector<std::byte>{std::byte{0x03}, std::byte{0x04}, std::byte{0x05}};
  };

  const auto result = run_sync([&]() -> awaitable<std::vector<std::byte>> {
    generator_stream stream(make_bytes());

    // Передача пустого буфера должна вернуть 0 и не сдвинуть позицию
    EXPECT_EQ(co_await stream.read(std::span<std::byte>{}), 0u);

    std::vector<std::byte> out;
    std::array<std::byte, 2> buf{};
    while (true) {
      const std::size_t n = co_await stream.read(buf);
      if (n == 0) {
        break;
      }
      out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n));
    }

    co_return out;
  }());

  const std::vector<std::byte> expected{
    std::byte{0x01}, std::byte{0x02}, std::byte{0x03}, std::byte{0x04}, std::byte{0x05}
  };
  EXPECT_EQ(result, expected);
}


TEST(generator_stream_test, propagates_generator_exceptions) {
  auto faulty = []() -> generator<std::string> {
    co_yield "partial";
    throw conserv::runtime_error("stream source error");
  };

  run_sync([&]() -> awaitable<void> {
    generator_stream stream(faulty());
    std::array<std::byte, 32> buf{};

    const std::size_t n = co_await stream.read(buf);
    EXPECT_EQ(n, 7u);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buf.data()), n), "partial");

    EXPECT_THROW(co_await stream.read(buf), conserv::runtime_error);
  }());
}


TEST(generator_stream_test, move_constructor_and_assignment) {
  auto make_chunks = []() -> generator<std::string> {
    co_yield "abc";
  };

  const std::string result = run_sync([&]() -> awaitable<std::string> {
    generator_stream first(make_chunks());
    generator_stream moved(std::move(first));

    std::array<std::byte, 2> buf{};
    EXPECT_EQ(co_await first.read(buf), 0u);

    generator_stream target(make_chunks());
    target = std::move(moved);
    EXPECT_EQ(co_await moved.read(buf), 0u);

    std::string out;
    while (true) {
      const std::size_t n = co_await target.read(buf);
      if (n == 0) {
        break;
      }
      out.append(reinterpret_cast<const char*>(buf.data()), n);
    }
    co_return out;
  }());

  EXPECT_EQ(result, "abc");
}
