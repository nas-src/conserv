module conserv.amqp:state;

import std;
import conserv;
import conserv.io;
import :error;
import :types;
import :frame;


namespace conserv::amqp::detail {


/// Промежуточный сборщик входящего сообщения из последовательности Method + Header + Body.
struct incoming_delivery_builder {
  delivery      msg{};
  std::uint64_t expected_body_size = 0;
  bool          active = false;
};


/// Внутреннее потокобезопасное состояние одного логического канала AMQP (`1..65535`).
class channel_state {
public:
  channel_state(std::uint16_t id, std::chrono::milliseconds rpc_timeout) noexcept;

  std::uint16_t id() const noexcept;

  bool is_open() const noexcept;

  /// Задаёт лимит буфера входящих сообщений перед отправкой `Basic.Consume`.
  void set_pending_consumer_capacity(std::size_t max_queue_size);

  /// Закрывает канал с ошибкой `err` и пробуждает все ожидающие RPC и консьюмеры.
  void fail_all(std::exception_ptr err) noexcept;

  /// Обрабатывает входящий фрейм метода для данного канала.
  void on_method(class_id cid, std::uint16_t method_id, std::span<const std::byte> args);

  /// Обрабатывает входящий фрейм заголовка контента (`Content Header`).
  void on_header(std::span<const std::byte> payload);

  /// Обрабатывает входящий фрагмент тела сообщения (`Content Body`).
  void on_body(std::span<const std::byte> payload);

  /// Ожидает ответный RPC-фрейм с заданными `class_id` и `method_id`.
  awaitable<std::vector<std::byte>> wait_rpc_reply(std::uint16_t expected_class, std::uint16_t expected_method);

  /// Извлекает следующее доставленное сообщение для указанного `consumer_tag`.
  awaitable<std::optional<delivery>> next_delivery(std::string_view consumer_tag);

  /// Локально закрывает очередь консьюмера после `Basic.Cancel-Ok`.
  void cancel_consumer_local(std::string_view consumer_tag);

private:
  /// Помещает собранное сообщение в очередь целевого консьюмера.
  void dispatch_delivery(delivery&& msg);

  /// Состояние одного ожидаемого RPC-ответа.
  struct pending_rpc {
    std::uint16_t          expected_class = 0;
    std::uint16_t          expected_method = 0;
    std::vector<std::byte> reply_args;
    bool                   completed = false;
    semaphore              done{0};
  };

  using delivery_queues_map = std::unordered_map<
    std::string,
    std::shared_ptr<
      queue<delivery>
    >
  >;

  mutable std::mutex           mutex_;
  std::uint16_t                id_ = 0;
  std::chrono::milliseconds    rpc_timeout_{std::chrono::seconds{15}};
  std::size_t                  pending_consumer_capacity_ = 1024;
  bool                         open_ = true;
  std::exception_ptr           fatal_error_;
  std::shared_ptr<pending_rpc> rpc_waiter_;
  incoming_delivery_builder    current_delivery_;
  delivery_queues_map          consumers_;
};


/// Общее потокобезопасное состояние TCP-соединения AMQP, мультиплексора каналов и очереди отправки.
class connection_state : public std::enable_shared_from_this<connection_state> {
public:
  connection_state(
    io::tcp_stream stream,
    std::uint32_t frame_max,
    std::chrono::seconds heartbeat,
    std::chrono::milliseconds handshake_timeout,
    std::chrono::milliseconds write_timeout,
    std::chrono::milliseconds rpc_timeout,
    std::optional<std::chrono::milliseconds> custom_read_timeout
  );

  bool is_open() const noexcept;

  std::uint32_t frame_max() const noexcept;

  std::chrono::seconds heartbeat() const noexcept;

  /// Применяет согласованные в `Connection.Tune` лимиты и обновляет таймауты сокета.
  void set_negotiated(std::uint16_t ch_max, std::uint32_t f_max, std::chrono::seconds hb) noexcept;

  /// Потокобезопасно отправляет готовый буфер байт в сокет под `write_mutex_`.
  awaitable<void> send_raw(std::span<const std::byte> bytes);

  /// Кодирует и отправляет один фрейм AMQP.
  awaitable<void> send_frame(frame_type type, std::uint16_t channel_id, std::span<const std::byte> payload);

  /// Кодирует и отправляет методный фрейм AMQP.
  awaitable<void> send_method(
    std::uint16_t channel_id,
    class_id cid,
    std::uint16_t method_id,
    std::span<const std::byte> args = {}
  );

  /// Сбрасывает буфер отправки в сокет.
  awaitable<void> flush_writer();

  /// Читает один полный фрейм AMQP из входного потока (используется на рукопожатии и в `reader_loop`).
  awaitable<raw_frame> read_frame_direct();

  /// Запускает фоновые корутины чтения фреймов и периодической отправки `Heartbeat`.
  void start_background_loops();

  /// Аварийно закрывает соединение, останавливает фоновые циклы и закрывает все активные каналы.
  void fail_connection(std::exception_ptr err) noexcept;

  /// Выделяет свободный идентификатор и регистрирует новый `channel_state`.
  std::shared_ptr<channel_state> allocate_channel();

  /// Удаляет канал из таблицы мультиплексора.
  void release_channel(std::uint16_t channel_id) noexcept;

  /// Выполняет штатное закрытие AMQP-соединения (`Connection.Close` / `Close-Ok`).
  awaitable<void> close_gracefully(std::uint16_t reply_code, std::string_view reply_text);

private:
  /// Фоновый цикл приёма и диспетчеризации входящих фреймов по каналам.
  awaitable<void> reader_loop();

  /// Фоновый цикл отправки контрольных `Heartbeat`-фреймов.
  awaitable<void> heartbeat_loop();

private:
  using channels_map = std::unordered_map<
    std::uint16_t,
    std::shared_ptr<channel_state>
  >;

  io::tcp_stream                           stream_;
  io::timeout_rw_stream                    timed_stream_;
  io::buffered_read_stream                 reader_;
  io::buffered_write_stream                writer_;
  std::uint16_t                            channel_max_ = 2047;
  std::uint32_t                            frame_max_ = 131072;
  std::chrono::seconds                     heartbeat_{60};
  std::chrono::milliseconds                write_timeout_{std::chrono::seconds{10}};
  std::chrono::milliseconds                rpc_timeout_{std::chrono::seconds{15}};
  std::optional<std::chrono::milliseconds> custom_read_timeout_;
  std::atomic<bool>                        open_{true};
  mutex                                    write_mutex_;
  std::stop_source                         bg_stop_;
  mutable std::mutex                       channels_mutex_;
  channels_map                             channels_;
  std::uint16_t                            next_channel_id_ = 1;
  std::exception_ptr                       fatal_error_;
  semaphore                                close_ok_sem_{0};
};


} // namespace conserv::amqp::detail
