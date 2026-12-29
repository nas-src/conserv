module conserv.log;

import std;
import conserv;
import :level;
import :record;
import :sink;
import :console_sink;
import :logger;


namespace conserv::log {
namespace {


struct transparent_string_hash {
  using is_transparent = void;

  std::size_t operator()(std::string_view sv) const noexcept {
    return std::hash<std::string_view>{}(sv);
  }
};


class log_runtime {
public:
  static log_runtime& instance() {
    static log_runtime rt;
    return rt;
  }

  log_runtime() {
    start_worker(log_config{});
  }

  ~log_runtime() {
    stop_worker();
  }

  level global_level() const noexcept {
    return global_level_.load(std::memory_order_relaxed);
  }

  void set_global_level(level lvl) noexcept {
    global_level_.store(lvl, std::memory_order_relaxed);
  }

  logger& get_or_create_logger(std::string_view name) {
    std::scoped_lock lock(loggers_mutex_);
    if (auto it = loggers_.find(name); it != loggers_.end()) {
      return *it->second;
    }
    auto ptr = std::make_unique<logger>(std::string(name));
    auto& ref = *ptr;
    loggers_.emplace(std::string(name), std::move(ptr));
    return ref;
  }

  void reconfigure(log_config cfg) {
    stop_worker();
    start_worker(std::move(cfg));
  }

  void enqueue(log_record&& rec) {
    std::unique_lock lock(queue_mutex_);
    if (!running_) {
      // Фоллбэк после shutdown(): пишем синхронно, чтобы не потерять критические сообщения
      if (!sinks_.empty()) {
        std::array single{std::move(rec)};
        for (const auto& s : sinks_) {
          s->write_batch(single);
          if (single[0].lvl >= level::error) {
            s->flush();
          }
        }
      }
      return;
    }

    if (queue_.size() >= capacity_) {
      if (overflow_ == overflow_policy::drop_newest) {
        return;
      }
      space_cv_.wait(lock, [&]() {
        return !running_ || queue_.size() < capacity_;
      });
      if (!running_) {
        return;
      }
    }

    const std::uint64_t seq = ++enqueued_seq_;
    queue_.push_back(queued_item{.seq = seq, .rec = std::move(rec)});
    const bool urgent = (queue_.back().rec.lvl >= level::error) || (queue_.size() >= capacity_ / 4);
    lock.unlock();

    if (urgent) {
      data_cv_.notify_one();
    }
  }

  void flush_sync() {
    std::unique_lock lock(queue_mutex_);
    if (!running_) {
      for (const auto& s : sinks_) {
        s->flush();
      }
      return;
    }
    const std::uint64_t target_seq = enqueued_seq_;
    flush_requested_ = true;
    data_cv_.notify_one();
    flushed_cv_.wait(lock, [&]() {
      return !running_ || flushed_seq_ >= target_seq;
    });
  }

  void shutdown_runtime() {
    stop_worker();
  }

private:
  struct queued_item {
    std::uint64_t seq = 0;
    log_record    rec{};
  };

  void start_worker(log_config cfg) {
    std::scoped_lock lock(queue_mutex_);
    global_level_.store(cfg.min_level, std::memory_order_relaxed);
    capacity_ = std::max<std::size_t>(cfg.queue_capacity, 16);
    flush_interval_ = cfg.flush_interval;
    overflow_ = cfg.overflow;
    sinks_ = std::move(cfg.sinks);
    queue_.clear();
    enqueued_seq_ = 0;
    flushed_seq_ = 0;
    flush_requested_ = false;
    running_ = true;

    worker_ = std::jthread([this](std::stop_token st) {
      worker_loop(st);
    });
  }

  void stop_worker() {
    {
      std::scoped_lock lock(queue_mutex_);
      if (!running_) {
        return;
      }
      running_ = false;
      flush_requested_ = true;
    }
    data_cv_.notify_all();
    space_cv_.notify_all();
    if (worker_.joinable()) {
      worker_.join();
    }
    flushed_cv_.notify_all();
  }

  void worker_loop(std::stop_token) {
    std::vector<queued_item> local_items;
    std::vector<log_record>  batch;
    local_items.reserve(256);
    batch.reserve(256);

    while (true) {
      bool do_flush = false;
      {
        std::unique_lock lock(queue_mutex_);
        data_cv_.wait_for(lock, flush_interval_, [&]() {
          return !running_ || !queue_.empty() || flush_requested_;
        });

        if (queue_.empty() && !running_) {
          for (const auto& s : sinks_) {
            s->flush();
          }
          flushed_seq_ = enqueued_seq_;
          flushed_cv_.notify_all();
          break;
        }

        while (!queue_.empty()) {
          local_items.push_back(std::move(queue_.front()));
          queue_.pop_front();
        }

        do_flush = flush_requested_;
        flush_requested_ = false;
      }

      if (!local_items.empty()) {
        space_cv_.notify_all();
        const std::uint64_t max_seq = local_items.back().seq;
        bool has_error = false;

        for (auto& item : local_items) {
          if (item.rec.lvl >= level::error) {
            has_error = true;
          }
          batch.push_back(std::move(item.rec));
        }
        local_items.clear();

        for (const auto& s : sinks_) {
          s->write_batch(batch);
          if (do_flush || has_error) {
            s->flush();
          }
        }
        batch.clear();

        {
          std::scoped_lock lock(queue_mutex_);
          flushed_seq_ = max_seq;
        }
        flushed_cv_.notify_all();
      } else if (do_flush) {
        for (const auto& s : sinks_) {
          s->flush();
        }
        {
          std::scoped_lock lock(queue_mutex_);
          flushed_seq_ = enqueued_seq_;
        }
        flushed_cv_.notify_all();
      }
    }
  }

private:
  using loggers_map = std::unordered_map<
    std::string,
    std::unique_ptr<logger>,
    transparent_string_hash,
    std::equal_to<>
  >;

  std::atomic<level>                 global_level_{level::info};
  std::mutex                         loggers_mutex_;
  loggers_map                        loggers_;
  std::mutex                         queue_mutex_;
  std::condition_variable            data_cv_;
  std::condition_variable            space_cv_;
  std::condition_variable            flushed_cv_;
  std::deque<queued_item>            queue_;
  std::size_t                        capacity_ = 8192;
  std::chrono::milliseconds          flush_interval_{10};
  overflow_policy                    overflow_ = overflow_policy::block;
  std::vector<std::shared_ptr<sink>> sinks_;
  std::uint64_t                      enqueued_seq_ = 0;
  std::uint64_t                      flushed_seq_ = 0;
  bool                               flush_requested_ = false;
  bool                               running_ = false;
  std::jthread                       worker_;
};


} // namespace


namespace detail {


void enqueue_record(log_record&& rec) {
  log_runtime::instance().enqueue(std::move(rec));
}

level global_min_level() noexcept {
  return log_runtime::instance().global_level();
}


} // namespace detail


void configure(log_config cfg) {
  log_runtime::instance().reconfigure(std::move(cfg));
}


void set_level(level lvl) noexcept {
  log_runtime::instance().set_global_level(lvl);
}


level get_level() noexcept {
  return log_runtime::instance().global_level();
}


logger& get_logger(std::string_view name) {
  return log_runtime::instance().get_or_create_logger(name);
}


void flush() {
  log_runtime::instance().flush_sync();
}


void shutdown() {
  log_runtime::instance().shutdown_runtime();
}


} // namespace conserv::log
