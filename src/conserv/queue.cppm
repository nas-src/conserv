export module conserv:queue;

import std;
import :awaitable;
import :error;
import :event_loop;
import :intrusive_list;


namespace conserv {


/// @brief Потокобезопасная асинхронная очередь (MPSC / MPMC) для обмена данными между корутинами.
///
/// Поддерживает как ограниченную ёмкость (`max_size > 0`) с автоматическим торможением
/// производителей (backpressure), так и безлимитный режим (`max_size == 0`).
/// Поддерживает кооперативную отмену через `std::stop_token` текущей корутины.
///
/// @tparam T Тип элементов очереди (должен поддерживать перемещение).
///
/// @note Тип является потокобезопасным, некопируемым и неперемещаемым (`non-copyable`, `non-movable`).
///
/// @code
/// conserv::queue<int> queue(10); // Ёмкость 10 элементов
///
/// // Производитель:
/// co_await queue.put(42);
/// queue.close();
///
/// // Потребитель:
/// while (auto value = co_await queue.get()) {
///   std::println("Received: {}", *value);
/// }
/// @endcode
export
template <std::movable T>
class queue {
public:
  /// @brief Создаёт асинхронную очередь.
  /// @param max_size Максимальное количество элементов в буфере (`0` — без ограничений).
  explicit queue(std::size_t max_size = 0) noexcept
    : max_size_(max_size) {
  }

  ~queue() = default;

  queue(const queue&) = delete;
  queue& operator=(const queue&) = delete;

  /// @brief Асинхронно помещает элемент в очередь.
  ///
  /// Если очередь имеет ограниченную ёмкость (`max_size > 0`) и заполнена, приостанавливает
  /// текущую корутину до появления свободного места, закрытия очереди или запроса отмены.
  ///
  /// @param item Элемент для добавления (перемещается в очередь).
  /// @throws conserv::logic_error Если очередь уже закрыта или была закрыта во время ожидания.
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  awaitable<void> put(T item) {
    auto token = co_await current_stop_token();
    co_await put_awaiter{*this, std::move(item), std::move(token)};
  }

  /// @brief Пытается добавить элемент в очередь без приостановки корутины.
  /// @param item Элемент для добавления.
  /// @return `true`, если элемент успешно добавлен; `false`, если очередь заполнена или закрыта.
  bool try_put(T item) {
    consumer_waiter* consumer_to_wake = nullptr;
    {
      std::lock_guard lock(mutex_);
      if (closed_) {
        return false;
      }

      if (!consumers_.empty()) {
        // Прямая передача ждущему потребителю минуя промежуточный буфер.
        consumer_to_wake = &consumers_.front();
        consumers_.pop_front();
        consumer_to_wake->item.emplace(std::move(item));
      } else {
        if (max_size_ > 0 && buffer_.size() >= max_size_) {
          return false;
        }
        buffer_.push_back(std::move(item));
        return true;
      }
    }

    // Пробуждаем потребителя строго после освобождения mutex_.
    if (consumer_to_wake->decided.exchange(true)) {
      consumer_to_wake->loop->schedule(consumer_to_wake->coroutine);
    }

    return true;
  }

  /// @brief Асинхронно извлекает следующий элемент из очереди.
  ///
  /// Если очередь пуста, приостанавливает текущую корутину до поступления нового элемента,
  /// вызова `close()` или срабатывания `std::stop_token`.
  ///
  /// @return Извлечённый элемент `T`, либо `std::nullopt`, если очередь закрыта и пуста.
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  awaitable<std::optional<T>> get() {
    auto token = co_await current_stop_token();
    co_return co_await get_awaiter{*this, std::move(token)};
  }

  /// @brief Пытается извлечь элемент из очереди без приостановки корутины.
  /// @return Извлечённый элемент `T`, либо `std::nullopt`, если очередь пуста.
  std::optional<T> try_get() {
    std::optional<T> result;
    producer_waiter* producer_to_wake = nullptr;
    {
      std::lock_guard lock(mutex_);
      if (buffer_.empty()) {
        return std::nullopt;
      }

      result.emplace(std::move(buffer_.front()));
      buffer_.pop_front();

      // Если в очереди ожидания есть производитель — сразу переносим его элемент
      // в освободившийся слот буфера (сохраняя порядок FIFO).
      if (!producers_.empty()) {
        producer_to_wake = &producers_.front();
        producers_.pop_front();
        buffer_.push_back(std::move(producer_to_wake->item));
        producer_to_wake->status = put_status::succeeded;
      }
    }

    // Пробуждаем производителя строго после освобождения mutex_.
    if (producer_to_wake && producer_to_wake->decided.exchange(true)) {
      producer_to_wake->loop->schedule(producer_to_wake->coroutine);
    }

    return result;
  }

  /// @brief Закрывает очередь и пробуждает все ожидающие корутины.
  ///
  /// После закрытия новые вызовы `put()` будут выбрасывать `conserv::logic_error`,
  /// а `get()` вернёт оставшиеся в буфере элементы, после чего будет возвращать `std::nullopt`.
  void close() noexcept {
    intrusive_list<consumer_waiter> wake_consumers;
    intrusive_list<producer_waiter> wake_producers;
    {
      std::lock_guard lock(mutex_);
      if (closed_) {
        return;
      }
      closed_ = true;

      // Переносим списки ожидающих в локальные интрузивные списки за O(1) без аллокаций.
      wake_consumers = std::move(consumers_);
      for (auto& p : producers_) {
        p.status = put_status::closed;
      }
      wake_producers = std::move(producers_);
    }

    while (!wake_consumers.empty()) {
      auto& c = wake_consumers.front();
      wake_consumers.pop_front();
      if (c.decided.exchange(true)) {
        c.loop->schedule(c.coroutine);
      }
    }

    while (!wake_producers.empty()) {
      auto& p = wake_producers.front();
      wake_producers.pop_front();
      if (p.decided.exchange(true)) {
        p.loop->schedule(p.coroutine);
      }
    }
  }

  /// @brief Проверяет, закрыта ли очередь.
  bool is_closed() const noexcept {
    std::lock_guard lock(mutex_);
    return closed_;
  }

  /// @brief Возвращает текущее количество элементов в буфере очереди.
  std::size_t size() const noexcept {
    std::lock_guard lock(mutex_);
    return buffer_.size();
  }

  /// @brief Проверяет, пуст ли буфер очереди.
  bool empty() const noexcept {
    std::lock_guard lock(mutex_);
    return buffer_.empty();
  }

  /// @brief Возвращает максимальную ёмкость очереди (`0` — без ограничений).
  std::size_t max_size() const noexcept {
    return max_size_;
  }

private:
  /// @brief Итоговый статус операции `put()`.
  enum class put_status : std::uint8_t {
    pending,   ///< Ожидание ещё не завершено.
    succeeded, ///< Элемент успешно передан в буфер или потребителю.
    closed,    ///< Очередь закрыта до передачи элемента (`conserv::logic_error`).
    cancelled, ///< Ожидание прервано по `std::stop_token` (`conserv::cancelled_error`).
  };

  /// @brief Базовый интрузивный узел ожидания с арбитром однократного возобновления.
  struct waiter_base : intrusive_list_hook<> {
    using stop_callback = std::stop_callback<std::function<void()>>;

    event_loop*                  loop = nullptr;  ///< Цикл событий для возобновления корутины.
    std::coroutine_handle<>      coroutine{};     ///< Дескриптор приостановленной корутины.
    std::atomic<bool>            decided{false};  ///< Арбитр однократного решения «кто возобновляет».
    std::optional<stop_callback> cancel_hook{};   ///< Крючок кооперативной отмены.
  };

  /// @brief Узел ожидающего потребителя (`get`).
  struct consumer_waiter : waiter_base {
    std::optional<T> item{};            ///< Слот для прямой передачи элемента.
    bool             cancelled = false; ///< Флаг отмены (выставляется только под `mutex_` до извлечения из списка).
  };

  /// @brief Узел ожидающего производителя (`put`).
  struct producer_waiter : waiter_base {
    T          item;                         ///< Перемещаемый элемент производителя.
    put_status status = put_status::pending; ///< Статус завершения операции.

    explicit producer_waiter(T&& value)
      : item(std::move(value)) {
    }
  };

private:
  /// @brief Обрабатывает запрос кооперативной отмены для ожидающего потребителя.
  void cancel_consumer(consumer_waiter& waiter) noexcept {
    {
      std::lock_guard lock(mutex_);
      if (!waiter.is_linked()) {
        // Узел уже извлечён вызовом put()/try_put() или close():
        // элемент уже передан потребителю (или очередь закрыта), отменять нельзя.
        return;
      }
      waiter.unlink();
      waiter.cancelled = true;
    }

    if (waiter.decided.exchange(true)) {
      waiter.loop->schedule(waiter.coroutine);
    }
  }

  /// @brief Обрабатывает запрос кооперативной отмены для ожидающего производителя.
  void cancel_producer(producer_waiter& waiter) noexcept {
    {
      std::lock_guard lock(mutex_);
      if (!waiter.is_linked()) {
        // Узел уже извлечён вызовом get()/try_get() или close():
        // элемент уже принят очередью (или очередь закрыта), отменять нельзя.
        return;
      }
      waiter.unlink();
      waiter.status = put_status::cancelled;
    }

    if (waiter.decided.exchange(true)) {
      waiter.loop->schedule(waiter.coroutine);
    }
  }

  /// @brief Объект ожидания (`awaiter`) для асинхронного извлечения элемента (`get`).
  struct get_awaiter {
    queue&          que;
    std::stop_token token;
    consumer_waiter waiter{};

    ~get_awaiter() noexcept {
      // Гарантируем потокобезопасное открепление узла под мьютексом при разрушении фрейма.
      std::lock_guard lock(que.mutex_);
      waiter.unlink();
    }

    bool await_ready() const noexcept {
      return token.stop_requested();
    }

    bool await_suspend(std::coroutine_handle<> caller) {
      auto& current_loop = event_loop::current();
      producer_waiter* producer_to_wake = nullptr;
      bool enqueued = false;

      {
        std::lock_guard lock(que.mutex_);
        if (!que.buffer_.empty()) {
          waiter.item.emplace(std::move(que.buffer_.front()));
          que.buffer_.pop_front();

          if (!que.producers_.empty()) {
            producer_to_wake = &que.producers_.front();
            que.producers_.pop_front();
            que.buffer_.push_back(std::move(producer_to_wake->item));
            producer_to_wake->status = put_status::succeeded;
          }
        } else if (que.closed_) {
          // Очередь пуста и закрыта — waiter.item остаётся std::nullopt.
          return false;
        } else {
          waiter.loop = &current_loop;
          waiter.coroutine = caller;
          que.consumers_.push_back(waiter);
          enqueued = true;
        }
      }

      if (!enqueued) {
        if (producer_to_wake && producer_to_wake->decided.exchange(true)) {
          producer_to_wake->loop->schedule(producer_to_wake->coroutine);
        }
        return false;
      }

      // Регистрируем крючок отмены вне блокировки очереди.
      if (token.stop_possible()) {
        waiter.cancel_hook.emplace(token, [this] {
          que.cancel_consumer(waiter);
        });
      }

      // Публикуем приостановку: если передача элемента, закрытие или отмена
      // уже сработали в окне регистрации, возобновляем корутину inline.
      return !waiter.decided.exchange(true);
    }

    std::optional<T> await_resume() {
      if (waiter.cancelled || (!waiter.item.has_value() && waiter.loop == nullptr && token.stop_requested())) {
        throw cancelled_error();
      }
      return std::move(waiter.item);
    }
  };

  /// @brief Объект ожидания (`awaiter`) для асинхронного добавления элемента (`put`).
  struct put_awaiter {
    queue&          que;
    std::stop_token token;
    producer_waiter waiter;

    put_awaiter(queue& q, T&& value, std::stop_token tok)
      : que(q)
      , token(std::move(tok))
      , waiter(std::move(value)) {
    }

    ~put_awaiter() noexcept {
      // Гарантируем потокобезопасное открепление узла под мьютексом при разрушении фрейма.
      std::lock_guard lock(que.mutex_);
      waiter.unlink();
    }

    bool await_ready() const noexcept {
      return token.stop_requested();
    }

    bool await_suspend(std::coroutine_handle<> caller) {
      auto& current_loop = event_loop::current();
      consumer_waiter* consumer_to_wake = nullptr;
      bool enqueued = false;

      {
        std::lock_guard lock(que.mutex_);
        if (que.closed_) {
          waiter.status = put_status::closed;
          return false;
        }

        if (!que.consumers_.empty()) {
          consumer_to_wake = &que.consumers_.front();
          que.consumers_.pop_front();
          consumer_to_wake->item.emplace(std::move(waiter.item));
          waiter.status = put_status::succeeded;
        } else if (que.max_size_ == 0 || que.buffer_.size() < que.max_size_) {
          que.buffer_.push_back(std::move(waiter.item));
          waiter.status = put_status::succeeded;
          return false;
        } else {
          waiter.loop = &current_loop;
          waiter.coroutine = caller;
          que.producers_.push_back(waiter);
          enqueued = true;
        }
      }

      if (!enqueued) {
        if (consumer_to_wake && consumer_to_wake->decided.exchange(true)) {
          consumer_to_wake->loop->schedule(consumer_to_wake->coroutine);
        }
        return false;
      }

      // Регистрируем крючок отмены вне блокировки очереди.
      if (token.stop_possible()) {
        waiter.cancel_hook.emplace(token, [this] {
          que.cancel_producer(waiter);
        });
      }

      // Публикуем приостановку: если слот освободился, очередь закрылась или
      // сработала отмена в окне регистрации, возобновляем корутину inline.
      return !waiter.decided.exchange(true);
    }

    void await_resume() {
      if (waiter.status == put_status::cancelled ||
          (waiter.status == put_status::pending && token.stop_requested())) {
        throw cancelled_error();
      }
      if (waiter.status != put_status::succeeded) {
        throw logic_error("cannot put item into a closed queue");
      }
    }
  };

private:
  const std::size_t               max_size_;       ///< Максимальная ёмкость буфера (`0` — без ограничений).
  mutable std::mutex              mutex_;          ///< Защита буфера, флага закрытия и очередей ожидания.
  std::deque<T>                   buffer_;         ///< Кольцевой/двусторонний буфер элементов.
  intrusive_list<consumer_waiter> consumers_;      ///< Очередь ожидающих потребителей (FIFO).
  intrusive_list<producer_waiter> producers_;      ///< Очередь ожидающих производителей (FIFO).
  bool                            closed_ = false; ///< Флаг закрытия очереди.
};


} // namespace conserv
