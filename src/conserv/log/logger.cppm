export module conserv.log:logger;

import std;
import conserv;
import :level;
import :record;
import :sink;
import :console_sink;


namespace conserv::log {
namespace detail {

void enqueue_record(log_record&& rec);
level global_min_level() noexcept;

} // namespace detail


/// @brief Политика поведения при переполнении очереди фонового логгера.
export
enum class overflow_policy : std::uint8_t {
  block,       ///< Приостановить вызывающий поток до освобождения места в очереди.
  drop_newest, ///< Отбросить новое сообщение без блокировки вызывающего потока.
};


/// @brief Глобальная конфигурация подсистемы логирования `conserv.log`.
export
struct log_config {
  /// @brief Глобальный минимальный уровень сообщений, пропускаемых в очередь.
  level min_level = level::info;

  /// @brief Максимальная ёмкость очереди записей перед срабатыванием `overflow_policy`.
  std::size_t queue_capacity = 8192;

  /// @brief Интервал периодического пробуждения фонового потока для сброса батча.
  std::chrono::milliseconds flush_interval = std::chrono::milliseconds{10};

  /// @brief Стратегия обработки переполнения очереди (`block` или `drop_newest`).
  overflow_policy overflow = overflow_policy::block;

  /// @brief Список активных приёмников, в которые фоновый поток записывает логи.
  std::vector<std::shared_ptr<sink>> sinks = {make_console_sink()};
};


/// @brief Обёртка формат-строки `std::format_string` с автоматическим захватом `std::source_location`.
export
template <typename... Args>
struct format_with_location {
  std::format_string<Args...> fmt; ///< Проверенная на этапе компиляции строка форматирования.
  std::source_location        loc; ///< Координаты места вызова (файл, строка, функция).

  /// @brief Конструирует обёртку из строкового литерала и автоматически фиксирует текущую позицию в коде.
  template <typename T>
  requires std::convertible_to<const T&, std::string_view>
  consteval format_with_location(
    const T& s,
    std::source_location l = std::source_location::current()
  ) : fmt(s), loc(l) {}
};


/// @brief Удобный псевдоним для строки форматирования с автоматическим захватом `std::source_location`.
export
template <typename... Args>
using fmt_loc = format_with_location<typename std::type_identity_t<Args>...>;


/// @brief Именованный логгер подсистемы (например, `"http.server"` или `"db.sqlite"`).
///
/// Позволяет задавать собственный локальный уровень фильтрации поверх глобального
/// и добавлять имя компонента в каждую запись лога.
export
class logger {
public:
  /// @brief Создаёт именованный логгер с опциональным локальным уровнем фильтрации.
  /// @param name Имя подсистемы или компонента.
  /// @param local_level Локальный порог уровня (если `std::nullopt`, наследуется глобальный).
  explicit logger(std::string name, std::optional<level> local_level = std::nullopt) noexcept
    : name_(std::move(name))
    , local_level_(local_level.value_or(level::off))
    , has_local_level_(local_level.has_value()) {
  }

  /// @brief Возвращает имя логгера.
  std::string_view name() const noexcept { return name_; }

  /// @brief Устанавливает локальный минимальный уровень для данного логгера.
  void set_level(level lvl) noexcept {
    local_level_.store(lvl, std::memory_order_relaxed);
    has_local_level_.store(true, std::memory_order_release);
  }

  /// @brief Сбрасывает локальный уровень, возвращая наследование глобального порога.
  void clear_level() noexcept {
    has_local_level_.store(false, std::memory_order_release);
  }

  /// @brief Возвращает действующий порог уровня (локальный, если задан, иначе глобальный).
  level effective_level() const noexcept {
    if (has_local_level_.load(std::memory_order_acquire)) {
      return local_level_.load(std::memory_order_relaxed);
    }
    return detail::global_min_level();
  }

  /// @brief Проверяет, будет ли сообщение уровня `lvl` принято этим логгером.
  bool is_enabled(level lvl) const noexcept {
    return lvl >= effective_level() && lvl != level::off;
  }

  /// @brief Форматирует и отправляет запись указанного уровня в фоновую очередь логгера.
  /// @param lvl Уровень важности сообщения.
  /// @param fmt_and_loc Формат-строка с захваченным `std::source_location`.
  /// @param args Аргументы форматирования для `std::format`.
  template <typename... Args>
  void write(level lvl, fmt_loc<Args...> fmt_and_loc, Args&&... args) const {
    if (!is_enabled(lvl)) {
      return;
    }
    log_record rec;
    rec.timestamp = std::chrono::system_clock::now();
    rec.lvl = lvl;
    rec.logger_name = name_;
    rec.location = fmt_and_loc.loc;
    rec.thread_id = std::this_thread::get_id();
    rec.message = std::format(fmt_and_loc.fmt, std::forward<Args>(args)...);
    detail::enqueue_record(std::move(rec));
  }

  /// @brief Форматирует и отправляет запись указанного уровня в фоновую очередь логгера
  ///        с явно заданными координатами исходного кода `loc`.
  ///
  /// Используется для проброса исходной позиции ошибки (например, `conserv::error_location::location()`)
  /// при перехвате исключений в middleware или отключения вывода координат (`std::source_location{}`).
  ///
  /// @tparam Args Типы аргументов форматирования.
  /// @param lvl Уровень важности сообщения.
  /// @param loc Координаты в исходном коде, привязываемые к записи журнала.
  /// @param fmt Строка форматирования `std::format_string`.
  /// @param args Аргументы форматирования для `std::format`.
  template <typename... Args>
  void write_with_location(
    level lvl,
    std::source_location loc,
    std::format_string<Args...> fmt,
    Args&&... args
  ) const {
    if (!is_enabled(lvl)) {
      return;
    }
    log_record rec;
    rec.timestamp = std::chrono::system_clock::now();
    rec.lvl = lvl;
    rec.logger_name = name_;
    rec.location = loc;
    rec.thread_id = std::this_thread::get_id();
    rec.message = std::format(fmt, std::forward<Args>(args)...);
    detail::enqueue_record(std::move(rec));
  }

  /// @brief Записывает сообщение уровня `level::trace`.
  template <typename... Args>
  void trace(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::trace, fmt, std::forward<Args>(args)...);
  }

  /// @brief Записывает сообщение уровня `level::debug`.
  template <typename... Args>
  void debug(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::debug, fmt, std::forward<Args>(args)...);
  }

  /// @brief Записывает сообщение уровня `level::info`.
  template <typename... Args>
  void info(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::info, fmt, std::forward<Args>(args)...);
  }

  /// @brief Записывает сообщение уровня `level::warn`.
  template <typename... Args>
  void warn(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::warn, fmt, std::forward<Args>(args)...);
  }

  /// @brief Записывает сообщение уровня `level::error`.
  template <typename... Args>
  void error(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::error, fmt, std::forward<Args>(args)...);
  }

  /// @brief Записывает сообщение уровня `level::fatal`.
  template <typename... Args>
  void fatal(fmt_loc<Args...> fmt, Args&&... args) const {
    write(level::fatal, fmt, std::forward<Args>(args)...);
  }

private:
  std::string        name_;
  std::atomic<level> local_level_{level::info};
  std::atomic<bool>  has_local_level_{false};
};


/// @brief Инициализирует или переконфигурирует глобальную систему логирования и запускает фоновый поток.
/// @param cfg Новая конфигурация приёмников, очереди и уровня фильтрации.
export
void configure(log_config cfg = {});

/// @brief Устанавливает глобальный минимальный уровень логирования без перезапуска фонового потока.
export
void set_level(level lvl) noexcept;

/// @brief Возвращает текущий глобальный минимальный уровень логирования.
export
level get_level() noexcept;

/// @brief Возвращает ссылку на именованный логгер (потокобезопасно создаёт его при первом обращении).
/// @param name Имя логгера (пустая строка `""` соответствует корневому логгеру).
export
logger& get_logger(std::string_view name);

/// @brief Синхронно дожидается записи всех накопленных в очереди сообщений во все приёмники.
export
void flush();

/// @brief Останавливает фоновый поток и гарантированно сбрасывает все буферы при завершении работы.
export
void shutdown();


/// @brief RAII-страж жизненного цикла подсистемы логирования.
///
/// Вызывает `configure()` при создании и `shutdown()` при выходе из области видимости.
export
class scoped_logger_runtime {
public:
  /// @brief Инициализирует подсистему логирования с переданной конфигурацией `cfg`.
  explicit scoped_logger_runtime(log_config cfg = {}) {
    configure(std::move(cfg));
  }

  /// @brief Останавливает фоновый поток и сбрасывает все буферы.
  ~scoped_logger_runtime() {
    shutdown();
  }

  scoped_logger_runtime(const scoped_logger_runtime&) = delete;
  scoped_logger_runtime& operator=(const scoped_logger_runtime&) = delete;
};


/// @brief Записывает сообщение уровня `level::trace` в корневой логгер.
export
template <typename... Args>
void trace(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::trace, fmt, std::forward<Args>(args)...);
}

/// @brief Записывает сообщение уровня `level::debug` в корневой логгер.
export
template <typename... Args>
void debug(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::debug, fmt, std::forward<Args>(args)...);
}

/// @brief Записывает сообщение уровня `level::info` в корневой логгер.
export
template <typename... Args>
void info(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::info, fmt, std::forward<Args>(args)...);
}

/// @brief Записывает сообщение уровня `level::warn` в корневой логгер.
export
template <typename... Args>
void warn(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::warn, fmt, std::forward<Args>(args)...);
}

/// @brief Записывает сообщение уровня `level::error` в корневой логгер.
export
template <typename... Args>
void error(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::error, fmt, std::forward<Args>(args)...);
}

/// @brief Записывает сообщение уровня `level::fatal` в корневой логгер.
export
template <typename... Args>
void fatal(fmt_loc<Args...> fmt, Args&&... args) {
  get_logger("").write(level::fatal, fmt, std::forward<Args>(args)...);
}


} // namespace conserv::log
