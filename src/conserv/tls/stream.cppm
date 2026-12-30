export module conserv.tls:stream;

import std;
import conserv;
import conserv.io;
import :config;
import :context;


namespace conserv::tls {
namespace detail {

class ssl_session_impl;

} // namespace detail


/// @brief Асинхронный двунаправленный TLS-поток поверх произвольного `io::rw_stream`.
///
/// Создаётся только через `connect()` или `accept()`, которые выполняют TLS handshake,
/// поэтому экземпляр всегда находится в установленном состоянии. Не владеет нижележащим
/// потоком: он должен оставаться валидным на протяжении жизни `ssl_stream`.
///
/// Поддерживает одну одновременную операцию `read()` и одну `write()` (как `tcp_stream`).
/// Все асинхронные операции поддерживают отмену через `std::stop_token` и наследуют
/// таймауты/ошибки нижележащего потока. После любой ошибки поток переходит в
/// неисправимое состояние (`fail-closed`).
export
class ssl_stream : public io::rw_stream {
public:
  /// @brief Выполняет клиентский TLS handshake поверх уже подключённого транспорта.
  /// @param inner Нижележащий двунаправленный поток.
  /// @param context Клиентский TLS-контекст.
  /// @param options Параметры handshake (имя сервера, проверка hostname).
  /// @return Готовый к обмену данными `ssl_stream`.
  /// @throws conserv::invalid_argument При пустом контексте или пустом `server_name`
  ///         при включённой проверке hostname.
  /// @throws error При ошибке TLS handshake или проверки сертификата.
  /// @throws Ошибки нижележащего потока (`cancelled_error`, `timeout_error`, `system_error`).
  static awaitable<ssl_stream> connect(
    io::rw_stream& inner,
    const client_context& context,
    client_options options
  );

  /// @brief Выполняет серверный TLS handshake поверх принятого соединения.
  /// @param inner Нижележащий двунаправленный поток.
  /// @param context Серверный TLS-контекст.
  /// @return Готовый к обмену данными `ssl_stream`.
  /// @throws conserv::invalid_argument При пустом контексте.
  /// @throws error При ошибке TLS handshake или проверки сертификата.
  /// @throws Ошибки нижележащего потока (`cancelled_error`, `timeout_error`, `system_error`).
  static awaitable<ssl_stream> accept(
    io::rw_stream& inner,
    const server_context& context
  );

public:
  ~ssl_stream() override;

  ssl_stream(const ssl_stream&) = delete;
  ssl_stream& operator=(const ssl_stream&) = delete;

  ssl_stream(ssl_stream&& rhs) noexcept;
  ssl_stream& operator=(ssl_stream&& rhs) noexcept;

  /// @brief Асинхронно читает расшифрованные данные в буфер.
  /// @param buffer Буфер для записи открытого текста.
  /// @return Количество прочитанных байт (`0` после получения `close_notify`).
  /// @throws error При ошибке протокола или неожиданном EOF без `close_notify`.
  /// @throws conserv::logic_error Если поток перемещён, остановлен или сломан.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Асинхронно шифрует и отправляет данные в нижележащий поток.
  /// @param buffer Данные открытого текста.
  /// @return Количество принятых и отправленных байт.
  /// @throws error При ошибке протокола.
  /// @throws conserv::logic_error Если поток перемещён, остановлен или сломан.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Отправляет оставшийся исходящий шифртекст в нижележащий поток.
  awaitable<void> flush() override;

  /// @brief Корректно завершает TLS-соединение, отправляя `close_notify`.
  ///
  /// Идемпотентна; не ждёт ответного `close_notify` от удалённой стороны.
  awaitable<void> shutdown();

  /// @brief Возвращает согласованный протокол ALPN (если был выбран).
  std::optional<std::string_view> alpn_protocol() const noexcept;

  /// @brief Возвращает согласованную версию TLS.
  /// @throws conserv::logic_error Если поток перемещён.
  tls_version negotiated_version() const;

private:
  explicit ssl_stream(std::unique_ptr<detail::ssl_session_impl> impl) noexcept;

  std::unique_ptr<detail::ssl_session_impl> impl_;
};


} // namespace conserv::tls
