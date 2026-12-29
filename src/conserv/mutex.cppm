export module conserv:mutex;

import std;
import :awaitable;
import :semaphore;


namespace conserv {


/// @brief Асинхронный мьютекс для взаимного исключения между корутинами.
///
/// В отличие от `std::mutex`, не блокирует поток ОС при ожидании и позволяет
/// безопасно выполнять `co_await` внутри критической секции, даже если корутина
/// после возобновления продолжит работу в другом потоке `loop_runner`.
///
/// @note Совместим со стандартным `std::unique_lock` (после захвата через `co_await mtx.lock()`
///       можно передать владение в `std::unique_lock lock(mtx, std::adopt_lock)`).
///
/// @code
/// conserv::mutex mtx;
///
/// conserv::task safe_write(conserv::io::write_stream& out, std::span<const std::byte> data) {
///   auto lock = co_await mtx.lock_scoped();
///   co_await out.write_all(data); // Безопасно держать блокировку через co_await
/// }
/// @endcode
export
class mutex {
public:
  mutex() noexcept;
  ~mutex() = default;

  mutex(const mutex&) = delete;
  mutex& operator=(const mutex&) = delete;

  /// @brief Асинхронно захватывает мьютекс, приостанавливая корутину при занятости.
  awaitable<void> lock();

  /// @brief Асинхронно захватывает мьютекс и возвращает RAII-гард `std::unique_lock<mutex>`.
  awaitable<std::unique_lock<mutex>> lock_scoped();

  /// @brief Пытается захватить мьютекс без приостановки корутины.
  /// @return `true`, если мьютекс успешно захвачен; иначе `false`.
  bool try_lock() noexcept;

  /// @brief Освобождает мьютекс, пробуждая следующую ожидающую корутину в порядке FIFO.
  void unlock() noexcept;

private:
  semaphore sem_;
};


inline mutex::mutex() noexcept
  : sem_(1) {
}


inline awaitable<void> mutex::lock() {
  co_await sem_.acquire();
}


inline awaitable<std::unique_lock<mutex>> mutex::lock_scoped() {
  co_await sem_.acquire();
  co_return std::unique_lock<mutex>{*this, std::adopt_lock};
}


inline bool mutex::try_lock() noexcept {
  return sem_.try_acquire();
}


inline void mutex::unlock() noexcept {
  sem_.release(1);
}


} // namespace conserv
