export module conserv:task;

import std;
import :awaitable;
import :error;


namespace conserv {


/// @brief Корневая фоновая задача для планирования в `event_loop`.
///
/// Не возвращает значение и не поддерживает `co_await`. После передачи в `event_loop::spawn`
/// управляет своим временем жизни самостоятельно и автоматически освобождает фрейм при завершении.
/// Поддерживает кооперативную отмену через `with_stop_token`: при возникновении
/// `conserv::cancelled_error` задача завершается штатно без вызова `std::terminate()`.
///
/// @note Тип является некопируемым (`move-only`). Если задача была создана, но не передана
///       в `event_loop::spawn`, её фрейм будет безопасно уничтожен в деструкторе `~task()`.
///
/// @code
/// conserv::task background_job() {
///   co_await conserv::sleep(100ms);
///   // после выхода из функции фрейм удалится автоматически
/// }
///
/// conserv::event_loop loop;
/// loop.spawn(background_job());
/// loop.run();
/// @endcode
export
class [[nodiscard]] task {
public:
  struct promise_type;

  /// @brief Дескриптор фрейма корутины.
  using coroutine_handle = std::coroutine_handle<promise_type>;

  struct promise_type : detail::stop_token_provider {
    task get_return_object() noexcept {
      return task{coroutine_handle::from_promise(*this)};
    }

    std::suspend_always initial_suspend() const noexcept {
      return {};
    }

    std::suspend_never final_suspend() const noexcept {
      return {};
    }

    void return_void() noexcept {}

    void unhandled_exception() noexcept {
      try {
        std::rethrow_exception(std::current_exception());
      } catch (const cancelled_error&) {
        // Штатная отмена фоновой задачи — безопасно завершаем корутину
      } catch (...) {
        std::terminate();
      }
    }
  };

public:
  /// @brief Создаёт пустую задачу, не связанную с корутиной.
  task() noexcept = default;

  /// @brief Создаёт задачу из дескриптора корутины.
  /// @param coroutine Дескриптор приостановленной корутины.
  explicit task(coroutine_handle coroutine) noexcept
    : coroutine_(coroutine) {
  }

  /// @brief Конструктор перемещения. Передаёт владение фреймом корутины от `rhs`.
  /// @param rhs Исходная задача (после перемещения становится пустой).
  task(task&& rhs) noexcept
    : coroutine_(std::exchange(rhs.coroutine_, {})) {
  }

  /// @brief Уничтожает фрейм корутины, если владение не было передано через `release()`.
  ~task() {
    if (coroutine_) {
      coroutine_.destroy();
    }
  }

  task(const task&) = delete;
  task& operator=(const task&) = delete;

  /// @brief Оператор перемещающего присваивания.
  /// @param rhs Исходная задача.
  /// @return Ссылка на `*this`.
  task& operator=(task&& rhs) noexcept {
    if (this != &rhs) {
      if (coroutine_) {
        coroutine_.destroy();
      }
      coroutine_ = std::exchange(rhs.coroutine_, {});
    }
    return *this;
  }

  /// @brief Извлекает дескриптор корутины и снимает с объекта `task` ответственность за его удаление.
  /// @return Дескриптор корутины для планировщика событий; текущий объект становится пустым.
  coroutine_handle release() noexcept {
    return std::exchange(coroutine_, {});
  }

private:
  void set_stop_token(std::stop_token token) noexcept {
    if (coroutine_) {
      coroutine_.promise().stop_token = std::move(token);
    }
  }

private:
  friend task with_stop_token(task, std::stop_token);

  coroutine_handle coroutine_{};
};


} // namespace conserv