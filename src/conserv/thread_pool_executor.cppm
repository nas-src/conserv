export module conserv:thread_pool_executor;

import std;
import :event_loop;
import :awaitable;


namespace conserv {


/// @brief Пул рабочих потоков для выполнения блокирующих или ресурсоёмких синхронных задач.
///
/// Позволяет асинхронно выгружать синхронный код (дисковый I/O, CPU-bound вычисления,
/// блокирующие вызовы сторонних C-библиотек) из корутин `event_loop` в фоновые потоки
/// и получать результат или исключение через `co_await`.
///
/// @note Тип является некопируемым.
///
/// @code
/// conserv::thread_pool_executor pool(4);
///
/// int hash = co_await pool.submit([](std::string data) {
///   return compute_heavy_hash(data);
/// }, std::move(payload));
/// @endcode
export
class thread_pool_executor {
public:
  /// @brief Возвращает глобальный разделяемый экземпляр пула потоков.
  ///
  /// Количество потоков по умолчанию соответствует числу аппаратных потоков CPU
  /// (`std::thread::hardware_concurrency()`, но не менее 2).
  ///
  /// @return Ссылка на глобальный `thread_pool_executor`.
  static thread_pool_executor& global();

public:
  /// @brief Создаёт пул с заданным количеством рабочих потоков.
  /// @param thread_count Количество потоков в пуле (по умолчанию — число ядер CPU, минимум 2).
  /// @throws conserv::invalid_argument Если `thread_count` равен нулю.
  explicit thread_pool_executor(
    std::size_t thread_count = std::max<std::size_t>(2, std::thread::hardware_concurrency())
  );

  /// @brief Ожидает завершения всех поставленных в очередь задач и останавливает рабочие потоки.
  ~thread_pool_executor();

  thread_pool_executor(const thread_pool_executor&) = delete;
  thread_pool_executor& operator=(const thread_pool_executor&) = delete;

  /// @brief Возвращает количество рабочих потоков в пуле.
  std::size_t thread_count() const noexcept;

  /// @brief Асинхронно выполняет синхронную функцию `fn(args...)` в одном из потоков пула.
  ///
  /// Приостанавливает текущую корутину, передаёт задачу в очередь пула потоков и
  /// возобновляет корутину в текущем `event_loop::current()` после завершения вычислений.
  /// Функция и аргументы передаются по ссылке без копирования (perfect forwarding).
  ///
  /// @warning Объект `awaitable`, возвращаемый `submit()`, должен быть передан в `co_await`
  ///          непосредственно в том же полном выражении, чтобы переданные ссылки и временные
  ///          аргументы оставались валидными до завершения задачи в пуле.
  ///
  /// @tparam Fn Тип вызываемого объекта.
  /// @tparam Args Типы аргументов вызова.
  /// @param fn Синхронная функция или функтор.
  /// @param args Аргументы для передачи в `fn`.
  /// @return Объект `awaitable<R>`, где `R` — тип возвращаемого значения `fn(args...)`.
  /// @throws conserv::logic_error Если ожидание выполняется вне активного цикла событий `event_loop::run()`.
  template <typename Fn, typename... Args>
  requires std::invocable<Fn, Args...>
  auto submit(Fn&& fn, Args&&... args) -> awaitable<std::invoke_result_t<Fn, Args...>> {
    using result_type = std::invoke_result_t<Fn, Args...>;
    using stored_type = std::conditional_t<
      std::is_void_v<result_type>,
      std::monostate,
      std::conditional_t<
        std::is_lvalue_reference_v<result_type>,
        std::reference_wrapper<std::remove_reference_t<result_type>>,
        result_type
      >
    >;

    struct task_awaiter {
      thread_pool_executor&      pool;
      std::function<void()>      work;
      std::exception_ptr         exception{};
      std::optional<stored_type> result{};

      bool await_ready() const noexcept {
        return false;
      }

      void await_suspend(std::coroutine_handle<> caller) {
        auto& loop = event_loop::current();

        pool.enqueue(make_invokable([this, &loop, caller]() {
          try {
            work();
          } catch (...) {
            exception = std::current_exception();
          }
          loop.schedule(caller);
        }));
      }

      result_type await_resume() {
        if (exception) {
          std::rethrow_exception(exception);
        }

        if constexpr (std::is_void_v<result_type>) {
          return;
        } else if constexpr (std::is_lvalue_reference_v<result_type>) {
          return result->get();
        } else {
          return std::move(*result);
        }
      }
    };

    task_awaiter awaiter{*this, {}, {}, {}};

    awaiter.work = [&awaiter, &fn, &args...]() {
      if constexpr (std::is_void_v<result_type>) {
        std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...);
      } else if constexpr (std::is_lvalue_reference_v<result_type>) {
        awaiter.result.emplace(std::ref(std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...)));
      } else {
        awaiter.result.emplace(std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...));
      }
    };

    co_return co_await awaiter;
  }

  /// @brief Ставит синхронную задачу в очередь пула потоков без ожидания результата.
  ///
  /// Исключения из задачи не прерывают рабочий поток и процесс: у `post()` нет канала
  /// возврата результата, поэтому они перехватываются и игнорируются. Для обработки
  /// ошибок используйте `submit()` и `co_await` его результата.
  template <typename Fn>
  requires std::invocable<Fn>
  void post(Fn&& fn) {
    enqueue(make_invokable(
      [fn = std::forward<Fn>(fn)]() mutable {
        try {
          std::invoke(fn);
        } catch (...) {
          // post() не возвращает результат вызывающему; не позволяем
          // исключению завершить рабочий поток и весь процесс.
        }
      }
    ));
  }

private:
  // Ручная реализация type-erasure для вызываемых объектов (аналог std::move_only_function)
  struct base_invokable {
    virtual ~base_invokable() = default;
    virtual void invoke() = 0;
  };

  using base_invokable_ptr = std::unique_ptr<
    base_invokable
  >;

  template <typename Fn>
  struct invokable final : base_invokable {
    Fn fn;

    template <typename U>
    explicit invokable(U&& f)
      : fn(std::forward<U>(f)) {
    }

    void invoke() override {
      std::invoke(fn);
    }
  };

  template <typename Fn>
  static base_invokable_ptr make_invokable(Fn&& fn) {
    return std::make_unique<invokable<std::decay_t<Fn>>>(std::forward<Fn>(fn));
  }

private:
  void worker_loop();
  void enqueue(base_invokable_ptr task);

private:
  std::mutex                        mutex_;
  std::condition_variable           cv_;
  std::queue<base_invokable_ptr>    tasks_;
  bool                              stopped_ = false;
  std::vector<std::jthread>         workers_;
};


} // namespace conserv
