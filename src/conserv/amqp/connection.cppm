export module conserv.amqp:connection;

import std;
import conserv;
import conserv.io;
import :error;
import :types;
import :channel;


namespace conserv::amqp {
namespace detail {

class connection_state;

} // namespace detail


/// @brief Параметры подключения к AMQP 0-9-1 брокеру (RabbitMQ / LavinMQ).
export
struct connection_options {
  /// @brief Доменное имя или IP-адрес хоста брокера.
  std::string host = "127.0.0.1";

  /// @brief TCP-порт брокера (по умолчанию стандартный порт AMQP `5672`).
  std::uint16_t port = 5672;

  /// @brief Имя пользователя для аутентификации по механизму SASL `PLAIN`.
  std::string username = "guest";

  /// @brief Пароль пользователя для аутентификации по механизму SASL `PLAIN`.
  std::string password = "guest";

  /// @brief Виртуальный хост (`vhost`) на стороне брокера.
  std::string vhost = "/";

  /// @brief Максимальное число одновременно открытых логических каналов (`0` — без ограничений со стороны клиента).
  std::uint16_t channel_max = 2047;

  /// @brief Максимальный допустимый размер одного AMQP-фрейма в байтах (по умолчанию 128 КБ).
  std::uint32_t frame_max = 131072;

  /// @brief Желаемый интервал отправки контрольных фреймов `Heartbeat` (`0s` — отключить).
  std::chrono::seconds heartbeat = std::chrono::seconds{60};

  /// @brief Максимальное время ожидания установки TCP-соединения и завершения AMQP-рукопожатия.
  std::chrono::milliseconds connect_timeout = std::chrono::seconds{10};

  /// @brief Таймаут ожидания одной операции записи данных в сокет.
  std::chrono::milliseconds write_timeout = std::chrono::seconds{10};

  /// @brief Таймаут ожидания ответа на синхронные RPC-методы канала (`Queue.Declare`, `Exchange.Declare`, `Basic.Consume` и др.).
  std::chrono::milliseconds rpc_timeout = std::chrono::seconds{15};

  /// @brief Пользовательский таймаут чтения из сокета; если не задан, вычисляется как `2 * negotiated_heartbeat`.
  std::optional<std::chrono::milliseconds> read_timeout{};

  /// @brief Отображаемое имя клиентского соединения в интерфейсе управления брокера (например, RabbitMQ Management UI).
  std::string connection_name;
};


/// @brief Асинхронное AMQP 0-9-1 соединение поверх `conserv::io::tcp_stream`.
///
/// Инкапсулирует TCP-сокет, рукопожатие SASL `PLAIN`, мультиплексирование логических
/// каналов, фоновую корутину чтения и маршрутизации входящих фреймов, а также
/// периодическую отправку и проверку `Heartbeat`-фреймов.
///
/// @note Тип является потокобезопасным, некопируемым, но поддерживающим перемещение (`move-only`).
export
class connection {
public:
  /// @brief Асинхронно устанавливает TCP-соединение с брокером и выполняет рукопожатие AMQP 0-9-1.
  /// @param opts Параметры хоста, учётных данных, vhost, таймаутов и heartbeat.
  /// @return Готовый к работе экземпляр `connection`.
  /// @throws conserv::amqp::authentication_error При неверном логине/пароле или отсутствии прав на vhost.
  /// @throws conserv::amqp::amqp_error При ошибке согласования параметров протокола AMQP.
  /// @throws conserv::timeout_error При превышении `connect_timeout`.
  /// @throws conserv::system_error При сетевой ошибке подключения.
  static awaitable<connection> connect(connection_options opts = {});

  /// @brief Создаёт пустой (неподключённый) объект `connection`.
  connection() noexcept = default;

  /// @brief Аварийно закрывает открытое соединение и освобождает сетевые ресурсы, если не был вызван `close()`.
  ~connection();

  connection(const connection&) = delete;
  connection& operator=(const connection&) = delete;

  /// @brief Конструктор перемещения. Передаёт владение активным соединением от `rhs` к `*this`.
  /// @param rhs Исходный объект соединения (после перемещения переходит в закрытое состояние).
  connection(connection&& rhs) noexcept;

  /// @brief Оператор перемещающего присваивания. Закрывает текущее соединение и забирает состояние у `rhs`.
  /// @param rhs Исходный объект соединения (после перемещения переходит в закрытое состояние).
  /// @return Ссылка на `*this`.
  connection& operator=(connection&& rhs) noexcept;

  /// @brief Проверяет, открыто ли соединение с брокером.
  /// @return `true`, если TCP-соединение и AMQP-сессия активны; иначе `false`.
  bool is_open() const noexcept;

  /// @brief Возвращает согласованный с брокером максимальный размер фрейма (в байтах).
  std::uint32_t frame_max() const noexcept;

  /// @brief Возвращает согласованный с брокером интервал отправки `Heartbeat`-фреймов.
  std::chrono::seconds heartbeat_interval() const noexcept;

  /// @brief Открывает новый логический канал (`Channel.Open`) внутри текущего соединения.
  /// @return Готовый к работе экземпляр `channel`.
  /// @throws conserv::amqp::connection_closed_error Если соединение закрыто.
  /// @throws conserv::amqp::amqp_error Если достигнут лимит `channel_max` или брокер отклонил открытие канала.
  /// @throws conserv::timeout_error При превышении `rpc_timeout`.
  awaitable<channel> open_channel();

  /// @brief Корректно завершает AMQP-соединение (`Connection.Close`), дожидается `Connection.Close-Ok` и останавливает фоновые задачи.
  /// @param reply_code Код завершения протокола AMQP (по умолчанию `200` — штатное завершение).
  /// @param reply_text Текстовое описание причины закрытия.
  awaitable<void> close(
    std::uint16_t reply_code = 200,
    std::string_view reply_text = "Normal shutdown"
  );

private:
  explicit connection(std::shared_ptr<detail::connection_state> state) noexcept;

private:
  std::shared_ptr<detail::connection_state> state_;
};


} // namespace conserv::amqp
