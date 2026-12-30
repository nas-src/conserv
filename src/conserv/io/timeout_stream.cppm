export module conserv.io:timeout_stream;

import std;
import conserv;
import :stream;


namespace conserv::io {


/// @brief Декоратор над `read_stream`, ограничивающий время каждой операции чтения `read()`.
///
/// Оборачивает каждый вызов `inner.read()` в `conserv::with_timeout()`. При вызове
/// унаследованного метода `read_exact()` таймаут применяется к каждой отдельной порции
/// чтения (таймаут неактивности / idle-таймаут), а не ко всему буферу целиком.
///
/// Если задан `timeout <= 0ms`, ограничение по времени отключается и вызовы
/// делегируются напрямую во внутренний поток без накладных расходов на таймер.
///
/// @note Не владеет внутренним потоком `inner` — его время жизни должно превышать
///       время жизни обёртки. Операции над перемещённым или созданным по умолчанию
///       объектом без привязанного потока выбрасывают `conserv::logic_error`.
///
/// @code
/// conserv::io::timeout_read_stream timed_in(tcp_socket, std::chrono::seconds{5});
/// std::array<std::byte, 1024> buf{};
/// std::size_t n = co_await timed_in.read(buf); // Выбросит conserv::timeout_error через 5с тишины
/// @endcode
export
class timeout_read_stream : public read_stream {
public:
  /// @brief Создаёт пустой объект `timeout_read_stream`.
  timeout_read_stream() = default;

  /// @brief Создаёт обёртку над потоком чтения с указанным таймаутом.
  /// @param inner Оборачиваемый поток чтения.
  /// @param timeout Максимальное время ожидания одной операции `read()` (`<= 0ms` — без таймаута).
  explicit timeout_read_stream(read_stream& inner, std::chrono::milliseconds timeout) noexcept;

  timeout_read_stream(const timeout_read_stream&) = delete;
  timeout_read_stream& operator=(const timeout_read_stream&) = delete;

  timeout_read_stream(timeout_read_stream&& rhs) noexcept;
  timeout_read_stream& operator=(timeout_read_stream&& rhs) noexcept;

  /// @brief Асинхронно читает доступные данные с учётом заданного таймаута.
  /// @param buffer Буфер для записи прочитанных байт.
  /// @return Количество фактически прочитанных байт (`0` при достижении конца потока / EOF).
  /// @throws conserv::timeout_error Если данные не поступили за время `timeout`.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::system_error При ошибке чтения из внутреннего потока.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

private:
  read_stream*              inner_ = nullptr;
  std::chrono::milliseconds timeout_{};
};


/// @brief Декоратор над `write_stream`, ограничивающий время каждой операции записи `write()`.
///
/// Оборачивает каждый вызов `inner.write()` в `conserv::with_timeout()`. При вызове
/// унаследованного метода `write_all()` таймаут применяется к каждой отдельной порции
/// отправки (таймаут неактивности / idle-таймаут), а не ко всему буферу целиком.
///
/// Если задан `timeout <= 0ms`, ограничение по времени отключается и вызовы
/// делегируются напрямую во внутренний поток без накладных расходов на таймер.
///
/// @note Не владеет внутренним потоком `inner` — его время жизни должно превышать
///       время жизни обёртки. Операции над перемещённым или созданным по умолчанию
///       объектом без привязанного потока выбрасывают `conserv::logic_error`.
///
/// @code
/// conserv::io::timeout_write_stream timed_out(tcp_socket, std::chrono::seconds{3});
/// co_await timed_out.write_all(payload); // Выбросит conserv::timeout_error при застое отправки > 3с
/// @endcode
export
class timeout_write_stream : public write_stream {
public:
  /// @brief Создаёт пустой объект `timeout_write_stream`.
  timeout_write_stream() = default;

  /// @brief Создаёт обёртку над потоком записи с указанным таймаутом.
  /// @param inner Оборачиваемый поток записи.
  /// @param timeout Максимальное время ожидания одной операции `write()` (`<= 0ms` — без таймаута).
  explicit timeout_write_stream(write_stream& inner, std::chrono::milliseconds timeout) noexcept;

  timeout_write_stream(const timeout_write_stream&) = delete;
  timeout_write_stream& operator=(const timeout_write_stream&) = delete;

  timeout_write_stream(timeout_write_stream&& rhs) noexcept;
  timeout_write_stream& operator=(timeout_write_stream&& rhs) noexcept;

  /// @brief Асинхронно записывает данные из буфера с учётом заданного таймаута.
  /// @param buffer Буфер данных для отправки.
  /// @return Количество фактически записанных байт.
  /// @throws conserv::timeout_error Если буфер отправки не освободился за время `timeout`.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::system_error При ошибке записи во внутренний поток.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Сбрасывает внутренние буферы потока в нижележащий транспорт.
  awaitable<void> flush() override;

private:
  write_stream*             inner_ = nullptr;
  std::chrono::milliseconds timeout_{};
};


/// @brief Декоратор над двунаправленным потоком `rw_stream` с таймаутами на чтение и запись.
///
/// Реализует интерфейс `rw_stream`, поэтому может передаваться в любой обобщённый код,
/// принимающий `conserv::io::rw_stream&` (например, буферизованные потоки или парсеры протоколов).
/// Значения таймаутов `<= 0ms` отключают ограничение времени для соответствующего направления.
///
/// Поддерживает одновременное выполнение одной операции `read()` и одной операции `write()`
/// из разных корутин, если это поддерживается внутренним потоком `inner`.
///
/// @note Не владеет внутренним потоком `inner` — его время жизни должно превышать
///       время жизни обёртки. Операции над перемещённым или созданным по умолчанию
///       объектом без привязанного потока выбрасывают `conserv::logic_error`.
///
/// @code
/// conserv::io::timeout_rw_stream stream(
///   tcp_socket,
///   std::chrono::seconds{10}, // таймаут на чтение
///   std::chrono::seconds{5}   // таймаут на запись
/// );
/// co_await stream.write_all(request);
/// co_await stream.read_exact(response);
/// @endcode
export
class timeout_rw_stream : public rw_stream {
public:
  /// @brief Создаёт пустой объект `timeout_rw_stream`.
  timeout_rw_stream() = default;

  /// @brief Создаёт двунаправленную обёртку с одинаковым таймаутом на чтение и запись.
  /// @param inner Оборачиваемый двунаправленный поток.
  /// @param timeout Таймаут на каждую операцию `read()` и `write()` (`<= 0ms` — без таймаута).
  timeout_rw_stream(rw_stream& inner, std::chrono::milliseconds timeout) noexcept;

  /// @brief Создаёт двунаправленную обёртку с раздельными таймаутами на чтение и запись.
  /// @param inner Оборачиваемый двунаправленный поток.
  /// @param read_timeout Таймаут на каждую операцию `read()` (`<= 0ms` — без таймаута).
  /// @param write_timeout Таймаут на каждую операцию `write()` (`<= 0ms` — без таймаута).
  timeout_rw_stream(
    rw_stream& inner,
    std::chrono::milliseconds read_timeout,
    std::chrono::milliseconds write_timeout
  ) noexcept;

  timeout_rw_stream(const timeout_rw_stream&) = delete;
  timeout_rw_stream& operator=(const timeout_rw_stream&) = delete;

  timeout_rw_stream(timeout_rw_stream&& rhs) noexcept;
  timeout_rw_stream& operator=(timeout_rw_stream&& rhs) noexcept;

  /// @brief Асинхронно читает доступные данные с учётом `read_timeout`.
  /// @param buffer Буфер для записи прочитанных байт.
  /// @return Количество фактически прочитанных байт (`0` при достижении конца потока / EOF).
  /// @throws conserv::timeout_error Если данные не поступили за время `read_timeout`.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::system_error При ошибке чтения из внутреннего потока.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Асинхронно записывает данные из буфера с учётом `write_timeout`.
  /// @param buffer Буфер данных для отправки.
  /// @return Количество фактически записанных байт.
  /// @throws conserv::timeout_error Если буфер отправки не освободился за время `write_timeout`.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::system_error При ошибке записи во внутренний поток.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Сбрасывает внутренние буферы потока в нижележащий транспорт.
  awaitable<void> flush() override;

private:
  rw_stream*                inner_ = nullptr;
  std::chrono::milliseconds read_timeout_{};
  std::chrono::milliseconds write_timeout_{};
};


} // namespace conserv::io