export module conserv.io:tcp_listener;

import std;
import conserv;
import :ip_address;
import :tcp_stream;


namespace conserv::io {


/// @brief Асинхронный TCP-сервер, принимающий входящие IPv4-подключения.
///
/// Инкапсулирует слушающий сокет по принципу RAII и автоматически закрывает его
/// при разрушении объекта. Ожидание новых клиентов выполняется неблокирующим образом
/// через активный `event_loop` и поддерживает кооперативную отмену через `std::stop_token`.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///
/// @code
/// auto listener = conserv::io::tcp_listener::bind(
///   conserv::io::ip_address::loopback(),
///   8080
/// );
///
/// auto client = co_await listener.accept();
/// @endcode
export
class tcp_listener {
public:
  /// @brief Создаёт сокет, привязывает его к указанному адресу и переводит в режим прослушивания.
  ///
  /// Автоматически включает опцию `SO_REUSEADDR` и переводит сокет в неблокирующий режим.
  /// Если передан `port = 0`, операционная система назначит свободный эфемерный порт,
  /// который можно узнать через `local_port()`.
  ///
  /// @param host Локальный IPv4-адрес для привязки (например, `ip_address::any()` или `ip_address::loopback()`).
  /// @param port Локальный номер порта (в хостовом порядке байт).
  /// @return Готовый к приёму подключений экземпляр `tcp_listener`.
  /// @throws conserv::system_error При ошибке создания, настройки или привязки сокета.
  static tcp_listener bind(const ip_address& host, std::uint16_t port);

public:
  /// @brief Создаёт пустой (непривязанный) объект `tcp_listener`.
  tcp_listener() noexcept;

  /// @brief Закрывает слушающий сокет (если он открыт) и освобождает системные ресурсы.
  ~tcp_listener();

  tcp_listener(const tcp_listener&) = delete;
  tcp_listener& operator=(const tcp_listener&) = delete;

  /// @brief Конструктор перемещения. Передаёт владение дескриптором от `rhs` к `*this`.
  /// @param rhs Исходный объект (после перемещения переходит в закрытое состояние).
  tcp_listener(tcp_listener&& rhs) noexcept;

  /// @brief Оператор перемещающего присваивания. Закрывает текущий сокет и забирает дескриптор у `rhs`.
  /// @param rhs Исходный объект (после перемещения переходит в закрытое состояние).
  /// @return Ссылка на `*this`.
  tcp_listener& operator=(tcp_listener&& rhs) noexcept;

  /// @brief Проверяет, открыт ли дескриптор слушающего сокета.
  /// @return `true`, если сокет содержит валидный дескриптор; иначе `false`.
  bool is_open() const noexcept;

  /// @brief Возвращает нативный системный дескриптор слушающего сокета.
  /// @return Дескриптор сокета либо `invalid_handle`, если сокет закрыт.
  std::uintptr_t native_handle() const noexcept;

  /// @brief Принудительно закрывает слушающий сокет до разрушения объекта.
  ///
  /// Повторный вызов на уже закрытом сокете безопасен и ничего не делает.
  void close() noexcept;

  /// @brief Возвращает локальный порт, к которому привязан сокет.
  /// @return Номер порта в хостовом порядке байт.
  /// @throws conserv::logic_error Если слушающий сокет закрыт.
  /// @throws conserv::system_error При ошибке вызова `getsockname()`.
  std::uint16_t local_port() const;

  /// @brief Асинхронно ожидает и принимает новое входящее TCP-соединение.
  ///
  /// Если очередь входящих подключений пуста, приостанавливает корутину в `event_loop`
  /// до появления нового клиента или запроса отмены. Возвращаемый `tcp_stream` уже
  /// настроен в неблокирующий режим.
  ///
  /// @warning Не вызывайте `accept()` конкурентно из нескольких корутин на одном экземпляре `tcp_listener`.
  ///
  /// @return Клиентский поток `tcp_stream` для обмена данными.
  /// @throws conserv::system_error При ошибке системного вызова `accept()` или ожидании готовности сокета.
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  /// @throws conserv::logic_error Если сокет закрыт или ожидание выполняется вне `event_loop::run()`.
  awaitable<tcp_stream> accept();

private:
  explicit tcp_listener(std::uintptr_t handle) noexcept;

private:
  std::uintptr_t handle_;
};


} // namespace conserv::io
