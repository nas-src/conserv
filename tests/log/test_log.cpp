#include <gtest/gtest.h>

import std;
import conserv;
import conserv.log;

namespace clog = conserv::log;


namespace {


/// @brief Временная директория с автоматической очисткой после завершения теста.
class temp_log_dir {
public:
  temp_log_dir() {
    const auto unique = std::format(
      "conserv_log_test_{}",
      std::chrono::steady_clock::now().time_since_epoch().count()
    );
    path_ = std::filesystem::temp_directory_path() / unique;
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
    std::filesystem::create_directories(path_, ec);
  }

  ~temp_log_dir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }

  const std::filesystem::path& path() const noexcept { return path_; }

private:
  std::filesystem::path path_{};
};


} // namespace


TEST(log_test, captures_message_level_and_source_location_in_background_worker) {
  std::vector<clog::log_record> captured;
  std::thread::id worker_tid{};
  const auto caller_tid = std::this_thread::get_id();

  {
    clog::scoped_logger_runtime runtime({
      .min_level = clog::level::trace,
      .flush_interval = std::chrono::milliseconds{5},
      .sinks = {
        clog::make_callback_sink([&](const clog::log_record& rec) {
          worker_tid = std::this_thread::get_id();
          captured.push_back(rec);
        }),
      },
    });

    const std::uint32_t expected_line = std::source_location::current().line() + 1;
    clog::info("User {} connected from port {}", "alice", 8080);

    clog::flush();

    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].lvl, clog::level::info);
    EXPECT_EQ(captured[0].logger_name, "");
    EXPECT_EQ(captured[0].message, "User alice connected from port 8080");
    EXPECT_EQ(captured[0].thread_id, caller_tid);
    EXPECT_NE(worker_tid, caller_tid); // Запись в sink выполнена в фоновом потоке
    EXPECT_EQ(captured[0].location.line(), expected_line);

    const std::string formatted = clog::format_record_text(captured[0], false, true);
    EXPECT_NE(formatted.find("[INFO ]"), std::string::npos);
    EXPECT_NE(formatted.find("test_log.cpp:"), std::string::npos);
    EXPECT_NE(formatted.find("User alice connected from port 8080"), std::string::npos);
  }
}


TEST(log_test, filters_by_global_and_named_logger_levels) {
  std::vector<clog::log_record> captured;

  clog::scoped_logger_runtime runtime({
    .min_level = clog::level::warn,
    .flush_interval = std::chrono::milliseconds{5},
    .sinks = {
      clog::make_callback_sink([&](const clog::log_record& rec) {
        captured.push_back(rec);
      }),
    },
  });

  auto& http_log = clog::get_logger("http.server");
  auto& db_log   = clog::get_logger("db.sqlite");

  // При глобальном уровне warn сообщения info и debug отфильтровываются
  clog::debug("ignored debug");
  clog::info("ignored info");
  http_log.info("ignored http info");
  clog::warn("global warning {}", 1);

  // Включаем debug только для http.server
  http_log.set_level(clog::level::debug);
  http_log.debug("http debug enabled");
  db_log.debug("db debug still ignored");

  // Меняем глобальный уровень на info и сбрасываем локальный порог http.server
  clog::set_level(clog::level::info);
  http_log.clear_level();
  http_log.debug("http debug ignored again");
  db_log.info("db info now accepted");

  clog::flush();

  ASSERT_EQ(captured.size(), 3u);
  EXPECT_EQ(captured[0].message, "global warning 1");
  EXPECT_EQ(captured[0].logger_name, "");

  EXPECT_EQ(captured[1].message, "http debug enabled");
  EXPECT_EQ(captured[1].logger_name, "http.server");
  EXPECT_EQ(captured[1].lvl, clog::level::debug);

  EXPECT_EQ(captured[2].message, "db info now accepted");
  EXPECT_EQ(captured[2].logger_name, "db.sqlite");
  EXPECT_EQ(captured[2].lvl, clog::level::info);
}


TEST(log_test, file_sink_writes_and_rotates_by_size) {
  temp_log_dir tmp;
  const auto log_path = tmp.path() / "service.log";

  {
    clog::scoped_logger_runtime runtime({
      .min_level = clog::level::info,
      .flush_interval = std::chrono::milliseconds{5},
      .sinks = {
        clog::make_file_sink({
          .path = log_path,
          .max_file_size = 220, // Маленький порог, чтобы гарантированно вызвать несколько ротаций
          .max_files = 2,
          .include_location = false,
        }),
      },
    });

    for (int i = 0; i < 15; ++i) {
      clog::info("rotation_test_entry_number_{:02d}_payload", i);
    }
    clog::flush();
  }

  const auto archive_1 = std::filesystem::path(log_path.string() + ".1");
  const auto archive_2 = std::filesystem::path(log_path.string() + ".2");
  const auto archive_3 = std::filesystem::path(log_path.string() + ".3");

  EXPECT_TRUE(std::filesystem::exists(log_path));
  EXPECT_TRUE(std::filesystem::exists(archive_1));
  EXPECT_TRUE(std::filesystem::exists(archive_2));
  EXPECT_FALSE(std::filesystem::exists(archive_3)); // Лимит max_files = 2 соблюдён

  std::ifstream ifs(log_path);
  const std::string active_content(
    (std::istreambuf_iterator<char>(ifs)),
    std::istreambuf_iterator<char>()
  );
  EXPECT_NE(active_content.find("rotation_test_entry_number_14_payload"), std::string::npos);
}


TEST(log_test, drops_records_when_queue_full_with_drop_newest_policy) {
  std::atomic<std::size_t> processed{0};

  clog::scoped_logger_runtime runtime({
    .min_level = clog::level::info,
    .queue_capacity = 16,
    .flush_interval = std::chrono::milliseconds{5},
    .overflow = clog::overflow_policy::drop_newest,
    .sinks = {
      clog::make_callback_sink([&](const clog::log_record&) {
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
        processed.fetch_add(1, std::memory_order_relaxed);
      }),
    },
  });

  // Мгновенно отправляем 200 сообщений в очередь размером 16 при медленном sink
  for (int i = 0; i < 200; ++i) {
    clog::info("burst message {}", i);
  }

  clog::flush();

  const std::size_t total = processed.load(std::memory_order_relaxed);
  EXPECT_GT(total, 0u);
  EXPECT_LT(total, 200u); // Часть сообщений при всплеске была отброшена без блокировки
}
