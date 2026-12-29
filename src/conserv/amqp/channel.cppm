export module conserv.amqp:channel;

import std;
import conserv;
import :error;
import :types;


namespace conserv::amqp {
namespace detail {

class connection_state;
class channel_state;

} // namespace detail


/// @brief Параметры объявления точки обмена (`Exchange.Declare`).
export
struct exchange_declare_options {
  /// @brief Имя точки обмена (не должно начинаться с `"amq."` для пользовательских обменников).
  std::string name;

  /// @brief Тип маршрутизации точки обмена (`direct`, `fanout`, `topic`, `headers`).
  exchange_type type = exchange_type::direct;

  /// @brief Пассивный режим: проверить существование обменника без его создания (при отсутствии закрывает канал с `404`).
  bool passive = false;

  /// @brief Сохранять ли точку обмена на диске между перезапусками брокера.
  bool durable = true;

  /// @brief Удалять ли точку обмена автоматически после отвязки всех очередей и обменников.
  bool auto_delete = false;

  /// @brief Внутренний обменник: запрещает прямую публикацию от клиентов (используется только для exchange-to-exchange привязок).
  bool internal = false;

  /// @brief Дополнительные аргументы точки обмена (например, `"alternate-exchange"`).
  field_table arguments;
};


/// @brief Параметры объявления очереди (`Queue.Declare`).
export
struct queue_declare_options {
  /// @brief Имя очереди (если пусто — брокер сгенерирует уникальное имя вида `"amq.gen-..."`).
  std::string name;

  /// @brief Пассивный режим: проверить существование очереди без её создания (при отсутствии закрывает канал с `404`).
  bool passive = false;

  /// @brief Сохранять ли очередь на диске между перезапусками брокера.
  bool durable = true;

  /// @brief Эксклюзивная очередь: доступна только текущему соединению и удаляется при его закрытии.
  bool exclusive = false;

  /// @brief Удалять ли очередь автоматически после отключения последнего консьюмера.
  bool auto_delete = false;

  /// @brief Дополнительные аргументы очереди (например, `"x-message-ttl"`, `"x-dead-letter-exchange"`, `"x-max-length"`).
  field_table arguments;
};


/// @brief Результат выполнения `Queue.Declare-Ok`.
export
struct queue_info {
  /// @brief Фактическое имя объявленной очереди (включая сгенерированное брокером).
  std::string name;

  /// @brief Текущее количество готовых к выдаче сообщений в очереди.
  std::uint32_t message_count = 0;

  /// @brief Текущее количество активных консьюмеров, подписанных на очередь.
  std::uint32_t consumer_count = 0;
};


/// @brief Параметры привязки или отвязки очереди от точки обмена (`Queue.Bind` / `Queue.Unbind`).
export
struct queue_bind_options {
  /// @brief Имя целевой очереди.
  std::string queue;

  /// @brief Имя точки обмена.
  std::string exchange;

  /// @brief Ключ или шаблон маршрутизации (например, `"orders.*"` для `topic`-обменника).
  std::string routing_key;

  /// @brief Дополнительные аргументы привязки (используются, например, для `headers`-обменников).
  field_table arguments;
};


/// @brief Настройки качества обслуживания канала (`Basic.Qos`).
export
struct qos_options {
  /// @brief Максимальное количество неподтверждённых сообщений, выдаваемых консьюмеру одновременно (`0` — без ограничения).
  std::uint16_t prefetch_count = 0;

  /// @brief Максимальный суммарный объём неподтверждённых сообщений в байтах (`0` — без ограничения по объёму).
  std::uint32_t prefetch_size = 0;

  /// @brief Применять ли лимит ко всему каналу целиком (`true`) или отдельно к каждому консьюмеру (`false`).
  bool global = false;
};


/// @brief Параметры публикации сообщения (`Basic.Publish`).
export
struct publish_options {
  /// @brief Вернуть сообщение клиенту через `Basic.Return`, если оно не попало ни в одну очередь.
  bool mandatory = false;

  /// @brief Требовать немедленной доставки активному консьюмеру (устаревший флаг AMQP 0-9-1, не поддерживается современным RabbitMQ).
  bool immediate = false;

  /// @brief Стандартные свойства заголовка сообщения (`content_type`, `headers`, `delivery_mode`, `correlation_id` и др.).
  basic_properties properties;
};


/// @brief Параметры подписки консьюмера (`Basic.Consume`).
export
struct consume_options {
  /// @brief Имя очереди для чтения сообщений.
  std::string queue;

  /// @brief Уникальный идентификатор подписки (если пусто — брокер назначит тег автоматически).
  std::string consumer_tag;

  /// @brief Не доставлять сообщения, опубликованные в этом же соединении.
  bool no_local = false;

  /// @brief Режим автоматического подтверждения: брокер считает сообщение доставленным сразу при отправке (без `basic_ack`).
  bool no_ack = false;

  /// @brief Запретить другим консьюмерам подписываться на эту очередь.
  bool exclusive = false;

  /// @brief Максимальный размер внутреннего буфера доставок на одного консьюмера в памяти клиента (защита от OOM).
  std::size_t max_queue_size = 1024;

  /// @brief Дополнительные аргументы подписки (например, `"x-priority"`).
  field_table arguments;
};


/// @brief Логический мультиплексированный канал поверх AMQP-соединения (`conserv::amqp::connection`).
///
/// Предоставляет методы управления топологией (обменники, очереди, привязки),
/// асинхронную публикацию сообщений (включая прямую сериализацию DTO через `conserv.schema`)
/// и потоковое чтение входящих доставок через `conserv::generator<delivery>`.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///       При разрушении открытого канала автоматически закрывает внутреннее состояние
///       и освобождает слот канала в родительском соединении.
export
class channel {
public:
  /// @brief Создаёт пустой (неоткрытый) объект `channel`.
  channel() noexcept = default;

  /// @brief Закрывает внутреннее состояние канала и освобождает его идентификатор в соединении.
  ~channel();

  channel(const channel&) = delete;
  channel& operator=(const channel&) = delete;

  /// @brief Конструктор перемещения. Передаёт владение открытым каналом от `rhs` к `*this`.
  /// @param rhs Исходный канал (после перемещения переходит в закрытое состояние).
  channel(channel&& rhs) noexcept;

  /// @brief Оператор перемещающего присваивания. Закрывает текущий канал и забирает состояние у `rhs`.
  /// @param rhs Исходный канал (после перемещения переходит в закрытое состояние).
  /// @return Ссылка на `*this`.
  channel& operator=(channel&& rhs) noexcept;

  /// @brief Возвращает числовой идентификатор канала (`1..65535`) или `0`, если канал пуст.
  std::uint16_t id() const noexcept;

  /// @brief Проверяет, открыты ли и сам канал, и родительское AMQP-соединение.
  bool is_open() const noexcept;

  /// @brief Объявляёт точку обмена (`Exchange.Declare`).
  /// @param opts Параметры имени, типа, долговечности и аргументов точки обмена.
  /// @throws conserv::amqp::channel_closed_error Если канал закрыт или брокер отклонил объявление (например, конфликт параметров).
  /// @throws conserv::timeout_error При превышении `rpc_timeout`.
  awaitable<void> exchange_declare(const exchange_declare_options& opts);

  /// @brief Удаляет точку обмена (`Exchange.Delete`).
  /// @param name Имя удаляемой точки обмена.
  /// @param if_unused Если `true`, удалить только при отсутствии привязанных очередей.
  awaitable<void> exchange_delete(std::string_view name, bool if_unused = false);

  /// @brief Объявляёт очередь (`Queue.Declare`) и возвращает её фактическое имя и статистику.
  /// @param opts Параметры имени, долговечности, эксклюзивности и аргументов очереди.
  /// @return Структура `queue_info` с именем очереди, количеством сообщений и консьюмеров.
  awaitable<queue_info> queue_declare(const queue_declare_options& opts = {});

  /// @brief Привязывает очередь к точке обмена по ключу маршрутизации (`Queue.Bind`).
  /// @param opts Параметры очереди, обменника, ключа маршрутизации и аргументов.
  awaitable<void> queue_bind(const queue_bind_options& opts);

  /// @brief Отвязывает очередь от точки обмена (`Queue.Unbind`).
  /// @param opts Параметры очереди, обменника, ключа маршрутизации и аргументов.
  awaitable<void> queue_unbind(const queue_bind_options& opts);

  /// @brief Очищает очередь от всех неподтверждённых/ожидающих сообщений (`Queue.Purge`).
  /// @param queue Имя очищаемой очереди.
  /// @return Количество удалённых из очереди сообщений.
  awaitable<std::uint32_t> queue_purge(std::string_view queue);

  /// @brief Удаляет очередь (`Queue.Delete`).
  /// @param queue Имя удаляемой очереди.
  /// @param if_unused Удалять только при отсутствии активных консьюмеров.
  /// @param if_empty Удалять только если очередь пуста.
  /// @return Количество удалённых вместе с очередью сообщений.
  awaitable<std::uint32_t> queue_delete(
    std::string_view queue,
    bool if_unused = false,
    bool if_empty = false
  );

  /// @brief Задаёт лимит неподтверждённых сообщений (`Basic.Qos`) для управления потоком (`backpressure`).
  /// @param opts Параметры `prefetch_count`, `prefetch_size` и области действия `global`.
  awaitable<void> qos(const qos_options& opts);

  /// @brief Включает режим подтверждений публикации брокером (`Confirm.Select` — расширение RabbitMQ/LavinMQ).
  awaitable<void> confirm_select();

  /// @brief Публикует бинарное сообщение (`Basic.Publish`) в указанную точку обмена.
  ///
  /// Автоматически разбивает полезную нагрузку на несколько фреймов `Content Body`,
  /// если её размер превышает согласованный `frame_max`.
  ///
  /// @param exchange Имя точки обмена (пустая строка `""` — стандартный `default exchange`).
  /// @param routing_key Ключ маршрутизации (или имя очереди при публикации в `""`).
  /// @param body Бинарное тело сообщения.
  /// @param opts Флаги `mandatory`/`immediate` и свойства `basic_properties`.
  awaitable<void> publish(
    std::string_view exchange,
    std::string_view routing_key,
    std::span<const std::byte> body,
    const publish_options& opts = {}
  );

  /// @brief Удобная перегрузка публикации строкового или текстового сообщения (`Basic.Publish`).
  /// @param exchange Имя точки обмена (пустая строка `""` — стандартный `default exchange`).
  /// @param routing_key Ключ маршрутизации.
  /// @param body Текстовое тело сообщения.
  /// @param opts Флаги и свойства заголовка сообщения (`basic_properties`).
  awaitable<void> publish(
    std::string_view exchange,
    std::string_view routing_key,
    std::string_view body,
    const publish_options& opts = {}
  );

  /// @brief Подтверждает успешную обработку одного или нескольких сообщений (`Basic.Ack`).
  /// @param delivery_tag Уникальный тег доставки, полученный в `delivery::delivery_tag`.
  /// @param multiple Если `true`, подтверждает все сообщения с тегами `<= delivery_tag` в этом канале.
  awaitable<void> ack(std::uint64_t delivery_tag, bool multiple = false);

  /// @brief Отклоняет одно или несколько сообщений с возможностью возврата в очередь (`Basic.Nack` — расширение RabbitMQ/LavinMQ).
  /// @param delivery_tag Тег доставки из `delivery::delivery_tag`.
  /// @param multiple Если `true`, отклоняет все неподтверждённые сообщения с тегами `<= delivery_tag`.
  /// @param requeue Если `true`, вернуть сообщение обратно в очередь; если `false`, удалить или отправить в Dead-Letter Exchange.
  awaitable<void> nack(
    std::uint64_t delivery_tag,
    bool multiple = false,
    bool requeue = true
  );

  /// @brief Отклоняет одно сообщение (`Basic.Reject`).
  /// @param delivery_tag Тег доставки из `delivery::delivery_tag`.
  /// @param requeue Если `true`, вернуть сообщение в очередь; иначе удалить или направить в DLX.
  awaitable<void> reject(std::uint64_t delivery_tag, bool requeue = true);

  /// @brief Регистрирует подписку на очередь (`Basic.Consume`) и возвращает асинхронный генератор доставок.
  ///
  /// Генератор работает в цикле `while (auto msg = co_await consumer.next())` до отмены подписки
  /// (`basic_cancel`), закрытия канала/соединения или срабатывания внешнего `std::stop_token` потребителя.
  ///
  /// @param opts Параметры очереди, тега консьюмера, `no_ack` и размера внутреннего буфера `max_queue_size`.
  /// @return Асинхронный генератор `conserv::generator<delivery>`.
  awaitable<generator<delivery>> consume(const consume_options& opts);

  /// @brief Отменяет активную подписку консьюмера (`Basic.Cancel`) и закрывает его генератор доставок.
  /// @param consumer_tag Идентификатор подписки (`delivery::consumer_tag`).
  awaitable<void> cancel(std::string_view consumer_tag);

  /// @brief Корректно закрывает логический канал (`Channel.Close`), дожидается `Channel.Close-Ok` и освобождает его слот.
  /// @param reply_code Код завершения протокола AMQP (по умолчанию `200`).
  /// @param reply_text Текстовое описание причины закрытия.
  awaitable<void> close(
    std::uint16_t reply_code = 200,
    std::string_view reply_text = "Normal shutdown"
  );

private:
  friend class connection;

  explicit channel(
    std::shared_ptr<detail::connection_state> conn,
    std::shared_ptr<detail::channel_state> state
  ) noexcept;

private:
  std::shared_ptr<detail::connection_state> conn_;
  std::shared_ptr<detail::channel_state>    state_;
};


} // namespace conserv::amqp
