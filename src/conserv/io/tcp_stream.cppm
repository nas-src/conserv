export module conserv.io:tcp_stream;

import std;
import conserv;
import :stream;
import :ip_address;


namespace conserv::io {


/// @brief Асинхронный двунаправленный TCP-поток (клиентское или принятое соединение).
///
/// Инкапсулирует системный дескриптор сокета по принципу RAII и автоматически
/// закрывает соединение при разрушении объекта. Реализует интерфейс `rw_stream`
/// для неблокирующего чтения и записи в контексте активного `event_loop`.
///
/// Поддерживается одновременное выполнение одной операции чтения (`read`) и одной
/// операции записи (`write`) из разных корутин. Конкурентные вызовы двух операций
/// одного типа (например, два одновременных `read()`) не допускаются.
/// Все асинхронные операции поддерживают кооперативную отмену через `std::stop_token`.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///
/// @code
/// auto stream = co_await conserv::io::tcp_stream::connect(
///   conserv::io::ip_address::loopback(),
///   8080
/// );
///
/// std::string_view msg = "ping";
/// co_await stream.write_all(std::as_bytes(std::span{msg}));
/// @endcode
export
class tcp_stream : public rw_stream {
public:
  /// @brief Асинхронно устанавливает TCP-соединение с указанным удалённым узлом.
  ///
  /// Создаёт неблокирующий IPv4-сокет, инициирует подключение и приостанавливает
  /// текущую корутину до завершения трёхстороннего рукопожатия (TCP handshake).
  ///
  /// @param host IPv4-адрес удалённого сервера.
  /// @param port Номер порта удалённого сервера (в хостовом порядке байт).
  /// @return Готовый к обмену данными экземпляр `tcp_stream`.
  /// @throws conserv::system_error При ошибке создания сокета, установке соединения или ожидании готовности сокета.
  /// @throws conserv::cancelled_error При отмене подключения через `std::stop_token`.
  /// @throws conserv::logic_error Если ожидание выполняется вне активного цикла событий `event_loop::run()`.
  static awaitable<tcp_stream> connect(ip_address host, std::uint16_t port);

  /// @brief Асинхронно устанавливает TCP-соединение по доменному имени или строковому IP-адресу.
  ///
  /// Выполняет неблокирующее разрешение имени через `thread_pool_executor::global()`
  /// (для IPv4-литералов выполняется быстрый разбор без пула потоков) и подключается к удалённому узлу.
  ///
  /// @param host Доменное имя (например, `"example.com"`) или строковый IPv4-адрес.
  /// @param port Номер порта удалённого сервера (в хостовом порядке байт).
  /// @return Готовый к обмену данными экземпляр `tcp_stream`.
  /// @throws conserv::invalid_argument Если `host` пуст.
  /// @throws conserv::system_error При ошибке DNS-резолвинга или установке TCP-соединения.
  /// @throws conserv::cancelled_error При отмене подключения через `std::stop_token`.
  static awaitable<tcp_stream> connect(std::string_view host, std::uint16_t port);


public:
  /// @brief Создаёт пустой (неподключённый) объект `tcp_stream`.
  tcp_stream() noexcept;

  /// @brief Создаёт `tcp_stream`, принимая владение существующим системным дескриптором сокета.
  /// @param handle Нативный дескриптор открытого неблокирующего сокета.
  explicit tcp_stream(std::uintptr_t handle) noexcept;

  /// @brief Закрывает сокет (если он открыт) и освобождает системные ресурсы.
  ~tcp_stream() override;

  tcp_stream(const tcp_stream&) = delete;
  tcp_stream& operator=(const tcp_stream&) = delete;

  /// @brief Конструктор перемещения. Передаёт владение дескриптором от `rhs` к `*this`.
  /// @param rhs Исходный поток (после перемещения переходит в закрытое состояние).
  tcp_stream(tcp_stream&& rhs) noexcept;

  /// @brief Оператор перемещающего присваивания. Закрывает текущий сокет и забирает дескриптор у `rhs`.
  /// @param rhs Исходный поток (после перемещения переходит в закрытое состояние).
  /// @return Ссылка на `*this`.
  tcp_stream& operator=(tcp_stream&& rhs) noexcept;

  /// @brief Возвращает нативный системный дескриптор сокета.
  /// @return Дескриптор сокета.
  std::uintptr_t native_handle() const noexcept;

  /// @brief Проверяет, открыт ли дескриптор сокета.
  /// @return `true`, если сокет содержит валидный дескриптор; иначе `false`.
  bool is_open() const noexcept;

  /// @brief Проверяет, не разорвано ли соединение удалённой стороной.
  ///
  /// Выполняет неблокирующую проверку состояния сокета (`MSG_PEEK | MSG_DONTWAIT`).
  /// @return `true`, если сокет открыт, соединение активно и не зафиксировано ошибок или FIN; иначе `false`.
  bool is_alive() const noexcept;

  /// @brief Принудительно закрывает сокет до разрушения объекта.
  ///
  /// Повторный вызов на уже закрытом сокете безопасен и ничего не делает.
  void close() noexcept;

  /// @brief Асинхронно читает доступные данные из сокета в буфер.
  ///
  /// Если в приёмном буфере ядра нет данных, приостанавливает корутину в `event_loop`
  /// до появления данных, закрытия соединения удалённой стороной или запроса отмены.
  ///
  /// @param buffer Буфер для записи прочитанных байт.
  /// @return Количество фактически прочитанных байт (`0` при корректном закрытии соединения пиром / EOF).
  /// @throws conserv::system_error При ошибке системного вызова `read()` или ожидании готовности сокета.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::logic_error Если сокет закрыт или ожидание выполняется вне `event_loop::run()`.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Асинхронно записывает данные из буфера в сокет.
  ///
  /// Если буфер отправки ядра заполнен, приостанавливает корутину в `event_loop`
  /// до освобождения места или запроса отмены. Может записать меньше байт, чем
  /// передано в `buffer` (для гарантированной отправки всего буфера используйте `write_all()`).
  ///
  /// @param buffer Буфер данных для отправки.
  /// @return Количество фактически отправленных байт.
  /// @throws conserv::system_error При ошибке системного вызова `write()` или ожидании готовности сокета.
  /// @throws conserv::cancelled_error При отмене операции через `std::stop_token`.
  /// @throws conserv::logic_error Если сокет закрыт или ожидание выполняется вне `event_loop::run()`.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

private:
  std::uintptr_t handle_;
};


} // namespace conserv::io
