export module conserv:loop_runner;

import std;
import :event_loop;


namespace conserv {


/// @brief Запускает и поддерживает выполнение `event_loop::run()` на пуле рабочих потоков.
///
/// При конструировании создаёт заданное количество фоновых потоков (`std::jthread`),
/// каждый из которых выполняет `loop.run()`. При разрушении объекта автоматически
/// вызывает `loop.stop()` и ожидает завершения всех рабочих потоков (RAII).
///
/// @note Тип является некопируемым и неперемещаемым (`non-copyable`, `non-movable`),
///       так как рабочие потоки удерживают ссылку на экземпляр `loop_runner`.
///
/// @code
/// conserv::event_loop loop;
/// loop.spawn(server_main());
///
/// conserv::loop_runner runner(loop, 4);
/// runner.wait(); // Блокируется до вызова loop.stop()
/// @endcode
export
class loop_runner {
public:
  /// @brief Создаёт пул потоков и немедленно запускает `loop.run()` в каждом потоке.
  /// @param loop Ссылка на цикл событий (должен оставаться валидным до завершения работы `loop_runner`).
  /// @param thread_count Количество рабочих потоков (по умолчанию — число ядер CPU, минимум 1).
  /// @throws conserv::invalid_argument Если `thread_count` равен нулю.
  explicit loop_runner(
    event_loop& loop,
    std::size_t thread_count = std::max<std::size_t>(1, std::thread::hardware_concurrency())
  );

  /// @brief Останавливает цикл событий (`loop.stop()`) и ожидает завершения всех рабочих потоков.
  ~loop_runner();

  loop_runner(const loop_runner&) = delete;
  loop_runner& operator=(const loop_runner&) = delete;

  /// @brief Возвращает количество рабочих потоков.
  std::size_t thread_count() const noexcept;

  /// @brief Ожидает завершения всех рабочих потоков (до вызова `loop.stop()`).
  /// @throws Любое неперехваченное исключение, возникшее внутри `event_loop::run()` в одном из потоков.
  void wait();

private:
  event_loop&               loop_;
  std::mutex                exception_mutex_;
  std::exception_ptr        exception_{nullptr};
  std::vector<std::jthread> workers_;
};


} // namespace conserv