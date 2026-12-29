module;

#include <signal.h>

export module conserv:signal_set;

import std;
import :awaitable;
import :error;


namespace conserv {


/// @brief Асинхронный ожидатель сигналов ОС (`SIGINT`, `SIGTERM` и др.).
///
/// При создании блокирует указанные сигналы в маске текущего потока (`pthread_sigmask`),
/// предотвращая немедленное аварийное завершение процесса ядром, и перенаправляет их
/// доставку в `event_loop`. При разрушении восстанавливает исходную маску сигналов.
///
/// @warning Создавайте `signal_set` в `main()` до запуска рабочих потоков `loop_runner`,
///          чтобы все потоки пула унаследовали заблокированную маску сигналов.
///
/// @note Тип является некопируемым и неперемещаемым (`non-copyable`, `non-movable`).
///
/// @code
/// int main() {
///   signal_set signals{SIGINT, SIGTERM};
///   event_loop loop;
///   // ...
/// }
/// @endcode
export
class signal_set {
public:
  /// @brief Блокирует указанный набор сигналов ОС и подготавливает их к асинхронному ожиданию.
  /// @param signals Список номеров POSIX-сигналов (например, `{SIGINT, SIGTERM}`).
  /// @throws conserv::invalid_argument Если список сигналов пуст или передан некорректный номер сигнала.
  /// @throws conserv::system_error При ошибке вызова `pthread_sigmask`.
  explicit signal_set(std::initializer_list<int> signals);

  /// @brief Восстанавливает исходную маску сигналов потока.
  ~signal_set() noexcept;

  signal_set(const signal_set&) = delete;
  signal_set& operator=(const signal_set&) = delete;

  /// @brief Асинхронно ожидает поступления любого из зарегистрированных сигналов.
  /// @return Номер сработавшего сигнала (например, `SIGINT` или `SIGTERM`).
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  /// @throws conserv::system_error При ошибке регистрации в системном мультиплексоре (`kqueue`/`epoll`).
  /// @throws conserv::logic_error Если ожидание выполняется вне `event_loop::run()`.
  awaitable<int> wait();

private:
  std::vector<int> signals_;
  sigset_t         old_mask_{};
  bool             mask_installed_ = false;
};

} // namespace conserv
