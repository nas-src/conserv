export module conserv:event_loop;

import std;
import :task;


namespace conserv {
namespace detail {

export
class event_loop_impl;

} // namespace detail


/// @brief Многопоточный цикл событий (event loop) на базе системного мультиплексора ввода-вывода.
///
/// Управляет очередью готовых к выполнению корутин, интрузивной кучей таймеров
/// и ожиданием событий ядра (`kqueue` на macOS, `epoll` на Linux). Поддерживает конкурентный запуск `run()`
/// из нескольких рабочих потоков (режим пула потоков).
///
/// @note Тип является некопируемым, и не поддерживающим перемещение.
///
/// @code
/// conserv::event_loop loop;
/// loop.spawn(my_coroutine());
/// loop.run();
/// @endcode
export
class event_loop {
public:
  /// @brief Возвращает ссылку на цикл событий, запущенный в текущем потоке.
  /// @return Ссылка на активный экземпляр `event_loop`.
  /// @throws conserv::logic_error Если метод вызван вне активного вызова `event_loop::run()`.
  static event_loop& current();

public:
  /// @brief Создаёт новый экземпляр цикла событий и инициализирует системную очередь ядра.
  /// @throws conserv::system_error При ошибке создания или инициализации системного мультиплексора (`kqueue`/`epoll`).
  event_loop();

  /// @brief Останавливает и освобождает системные ресурсы цикла событий.
  ~event_loop();

  event_loop(const event_loop&) = delete;
  event_loop& operator=(const event_loop&) = delete;

  /// @brief Запускает цикл обработки событий в текущем потоке до вызова `stop()`.
  ///
  /// В процессе работы устанавливает текущий экземпляр в `event_loop::current()`
  /// и восстанавливает предыдущее значение при выходе.
  ///
  /// @note Метод потокобезопасен и может вызываться одновременно из нескольких потоков.
  void run();

  /// @brief Потокобезопасно инициирует остановку цикла событий во всех потоках, вызвавших `run()`.
  ///
  /// Пробуждает все спящие рабочие потоки, чтобы они могли корректно выйти из `run()`.
  void stop() noexcept;

  /// @brief Планирует корневую фоновую задачу для выполнения в цикле событий.
  /// @param tsk Задача, передающая владение своим фреймом корутины планировщику.
  /// @note Метод потокобезопасен и может вызываться из любого потока.
  void spawn(task tsk);

  /// @brief Планирует корневую фоновую задачу с привязкой токена кооперативной отмены.
  /// @param tsk Задача, передающая владение своим фреймом корутины планировщику.
  /// @param token Токен отмены, который будет унаследован всеми дочерними корутинами задачи.
  void spawn(task tsk, std::stop_token token);

  /// @brief Потокобезопасно ставит приостановленную корутину в очередь на возобновление.
  /// @param coroutine Дескриптор приостановленной корутины (пустой дескриптор игнорируется).
  void schedule(std::coroutine_handle<> coroutine);

private:
  static inline thread_local event_loop* current_ = nullptr;

  std::unique_ptr<detail::event_loop_impl> impl_;
};


} // namespace conserv
