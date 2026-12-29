#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;

using conserv::task;
using conserv::event_loop;
using conserv::io::file_stream;
using conserv::io::read_stream;
using conserv::io::write_stream;


namespace {


class temp_dir_fixture : public ::testing::Test {
protected:
  std::filesystem::path dir_path;

  void SetUp() override {
    const auto unique_name = std::format(
      "conserv_test_{}_{}",
      ::testing::UnitTest::GetInstance()->current_test_info()->name(),
      std::chrono::steady_clock::now().time_since_epoch().count()
    );
    dir_path = std::filesystem::temp_directory_path() / unique_name;
    std::filesystem::create_directories(dir_path);
  }

  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(dir_path, ec);
  }
};

std::span<const std::byte> as_bytes(std::string_view sv) noexcept {
  return std::as_bytes(std::span{sv});
}


} // namespace


TEST_F(temp_dir_fixture, default_constructed_and_closed_stream_throws) {
  event_loop loop;
  file_stream empty_file;

  EXPECT_FALSE(empty_file.is_open());
  empty_file.close(); // Повторное закрытие безопасно

  EXPECT_THROW(empty_file.tell(), std::system_error);
  EXPECT_THROW(empty_file.size(), std::system_error);
  EXPECT_THROW(empty_file.seek(0), std::system_error);

  bool read_threw = false;
  bool write_threw = false;
  bool flush_threw = false;

  auto coro = [&]() -> task {
    std::array<std::byte, 8> buf{};
    try {
      co_await empty_file.read(buf);
    } catch (const std::system_error&) {
      read_threw = true;
    }

    try {
      co_await empty_file.write(buf);
    } catch (const std::system_error&) {
      write_threw = true;
    }

    try {
      co_await empty_file.flush();
    } catch (const std::system_error&) {
      flush_threw = true;
    }

    event_loop::current().stop();
  };

  loop.spawn(coro());
  loop.run();

  EXPECT_TRUE(read_threw);
  EXPECT_TRUE(write_threw);
  EXPECT_TRUE(flush_threw);
}


TEST_F(temp_dir_fixture, open_nonexistent_for_read_throws) {
  event_loop loop;
  const auto missing_file = dir_path / "does_not_exist.bin";
  bool caught_error = false;

  auto coro = [&]() -> task {
    try {
      auto file = co_await file_stream::open(missing_file, std::ios::in);
      (void)file;
    } catch (const std::system_error&) {
      caught_error = true;
    }

    event_loop::current().stop();
  };

  loop.spawn(coro());
  loop.run();

  EXPECT_TRUE(caught_error);
}


TEST_F(temp_dir_fixture, create_write_flush_and_read_back) {
  event_loop loop;
  const auto file_path = dir_path / "sample.bin";
  const std::string content = "Hello, async file_stream!\nLine 2.";
  std::string read_back;

  auto coro = [&]() -> task {
    // 1. Создаём и записываем
    {
      auto out = co_await file_stream::open(file_path, std::ios::out | std::ios::trunc);
      EXPECT_TRUE(out.is_open());

      co_await out.write_all(as_bytes(content));
      co_await out.flush();

      EXPECT_EQ(out.tell(), content.size());
      EXPECT_EQ(out.size(), content.size());
      out.close();
      EXPECT_FALSE(out.is_open());
    }

    // 2. Открываем на чтение и проверяем содержимое + EOF
    {
      auto in = co_await file_stream::open(file_path, std::ios::in);
      EXPECT_TRUE(in.is_open());
      EXPECT_EQ(in.size(), content.size());

      std::vector<std::byte> buffer(content.size());
      co_await in.read_exact(buffer);
      read_back.assign(reinterpret_cast<const char*>(buffer.data()), buffer.size());

      std::array<std::byte, 16> extra{};
      const std::size_t eof_read = co_await in.read(extra);
      EXPECT_EQ(eof_read, 0u);
    }

    event_loop::current().stop();
  };

  loop.spawn(coro());
  loop.run();

  EXPECT_EQ(read_back, content);
}


TEST_F(temp_dir_fixture, seek_and_overwrite_in_read_write_mode) {
  event_loop loop;
  const auto file_path = dir_path / "seek_test.bin";
  std::string final_content;

  auto coro = [&]() -> task {
    // Создаём файл с начальным содержимым
    auto file = co_await file_stream::open(
      file_path,
      std::ios::in | std::ios::out | std::ios::trunc
    );

    co_await file.write_all(as_bytes("0123456789"));
    EXPECT_EQ(file.size(), 10u);

    // Переходим на позицию 3 и перезаписываем 4 байта
    const auto new_pos = file.seek(3, std::ios::beg);
    EXPECT_EQ(new_pos, 3u);
    EXPECT_EQ(file.tell(), 3u);

    co_await file.write_all(as_bytes("ABCD"));
    EXPECT_EQ(file.tell(), 7u);

    // Сдвигаемся на -2 от конца (позиция 8) и дописываем "XY"
    EXPECT_EQ(file.seek(-2, std::ios::end), 8u);
    co_await file.write_all(as_bytes("XY"));

    // Возвращаемся в начало и читаем весь файл
    EXPECT_EQ(file.seek(0, std::ios::beg), 0u);
    std::vector<std::byte> buf(10);
    co_await file.read_exact(buf);
    final_content.assign(reinterpret_cast<const char*>(buf.data()), buf.size());

    event_loop::current().stop();
  };

  loop.spawn(coro());
  loop.run();

  EXPECT_EQ(final_content, "012ABCD7XY");
}


TEST_F(temp_dir_fixture, noreplace_fails_if_file_already_exists) {
  event_loop loop;
  const auto file_path = dir_path / "exclusive.bin";
  bool second_open_failed = false;

  auto coro = [&]() -> task {
    // Первый вызов создаёт файл
    auto f1 = co_await file_stream::open(file_path, std::ios::out | std::ios::noreplace);
    EXPECT_TRUE(f1.is_open());
    f1.close();

    // Второй вызов с std::ios::noreplace должен выбросить std::system_error
    try {
      auto f2 = co_await file_stream::open(file_path, std::ios::out | std::ios::noreplace);
      (void)f2;
    } catch (const std::system_error&) {
      second_open_failed = true;
    }

    event_loop::current().stop();
  };

  loop.spawn(coro());
  loop.run();

  EXPECT_TRUE(second_open_failed);
}


TEST_F(temp_dir_fixture, works_polymorphically_via_rw_stream_interface) {
  event_loop loop;
  const auto file_path = dir_path / "poly.bin";
  const std::string payload = "polymorphic_rw_stream_data";
  std::string result;

  auto copy_chunk = [](read_stream& src, write_stream& dst, std::size_t bytes_count) -> conserv::awaitable<void> {
    std::vector<std::byte> buf(bytes_count);
    co_await src.read_exact(buf);
    co_await dst.write_all(buf);
  };

  auto tsk = [&]() -> task {
    auto file = co_await file_stream::open(
      file_path,
      std::ios::in | std::ios::out | std::ios::trunc
    );

    write_stream& writer = file;
    co_await writer.write_all(as_bytes(payload));

    file.seek(0, std::ios::beg);

    const auto copy_path = dir_path / "poly_copy.bin";
    auto copy_file = co_await file_stream::open(
      copy_path,
      std::ios::in | std::ios::out | std::ios::trunc
    );

    co_await copy_chunk(file, copy_file, payload.size());

    copy_file.seek(0, std::ios::beg);
    std::vector<std::byte> verify(payload.size());
    co_await copy_file.read_exact(verify);
    result.assign(reinterpret_cast<const char*>(verify.data()), verify.size());

    event_loop::current().stop();
  };

  loop.spawn(tsk());
  loop.run();

  EXPECT_EQ(result, payload);
}
