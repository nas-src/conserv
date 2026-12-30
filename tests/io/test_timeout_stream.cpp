#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
#include "test_support.hpp"

using namespace std::chrono_literals;
using namespace conserv;
using namespace conserv::io;

namespace {

class noop_rw_stream final : public rw_stream {
public:
  awaitable<std::size_t> read(std::span<std::byte> /*buffer*/) override {
    co_return 0;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    co_return buffer.size();
  }

  awaitable<void> flush() override {
    co_return;
  }
};

class slow_read_stream final : public read_stream {
public:
  awaitable<std::size_t> read(std::span<std::byte> /*buffer*/) override {
    co_await sleep(200ms);
    co_return 0;
  }
};

} // namespace


TEST(timeout_stream_test, detached_and_moved_from_state_throws) {
  std::array<std::byte, 4> buf{};

  timeout_read_stream empty_reader;
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    (void)co_await empty_reader.read(buf);
  }()), conserv::logic_error);

  timeout_write_stream empty_writer;
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    (void)co_await empty_writer.write(buf);
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await empty_writer.flush();
  }()), conserv::logic_error);

  timeout_rw_stream empty_rw;
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    (void)co_await empty_rw.read(buf);
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    (void)co_await empty_rw.write(buf);
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    co_await empty_rw.flush();
  }()), conserv::logic_error);
}


TEST(timeout_stream_test, move_preserves_stream_and_timeout) {
  slow_read_stream slow;
  timeout_read_stream timed_reader(slow, 10ms);
  timeout_read_stream moved_reader(std::move(timed_reader));

  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await timed_reader.read(buf);
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await moved_reader.read(buf);
  }()), conserv::timeout_error);

  timeout_read_stream assigned_reader(slow, 1s);
  assigned_reader = std::move(moved_reader);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await moved_reader.read(buf);
  }()), conserv::logic_error);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await assigned_reader.read(buf);
  }()), conserv::timeout_error);

  noop_rw_stream inner;
  timeout_rw_stream timed_rw(inner, 0ms);
  timeout_rw_stream moved_rw(std::move(timed_rw));
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await timed_rw.read(buf);
  }()), conserv::logic_error);

  timeout_rw_stream target_rw;
  target_rw = std::move(moved_rw);
  EXPECT_THROW(run_sync([&]() -> awaitable<void> {
    std::array<std::byte, 1> buf{};
    (void)co_await moved_rw.read(buf);
  }()), conserv::logic_error);

  run_sync([&]() -> awaitable<void> {
    const std::string payload = "data";
    EXPECT_EQ(
      co_await target_rw.write(std::as_bytes(std::span{payload})),
      payload.size()
    );
    co_await target_rw.flush();
  }());
}
