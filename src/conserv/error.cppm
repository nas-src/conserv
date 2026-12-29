export module conserv:error;

import std;


namespace conserv {


/// @brief Базовый класс-примесь для хранения места возникновения исключения (`std::source_location`).
///
/// Позволяет перехватывать любые исключения библиотеки через `const conserv::error_location&`
/// для логирования имени файла, номера строки и функции, в которых произошла ошибка.
export
class error_location {
public:
  /// @brief Сохраняет информацию о точке вызова конструктора.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit error_location(std::source_location loc = std::source_location::current()) noexcept
    : location_(loc) {
  }

  /// @brief Виртуальный деструктор.
  virtual ~error_location() = default;

  /// @brief Возвращает информацию о месте в коде, где было создано исключение.
  /// @return Константная ссылка на `std::source_location`.
  const std::source_location& location() const noexcept {
    return location_;
  }

private:
  std::source_location location_;
};


/// @brief Исключение для ошибок времени выполнения, не относящихся к системным вызовам ОС.
///
/// Наследует `std::runtime_error` и `error_location`, обеспечивая совместимость
/// со стандартной иерархией исключений и сохраняя контекст возникновения ошибки.
export
class runtime_error : public std::runtime_error, public error_location {
public:
  /// @brief Создаёт исключение времени выполнения.
  /// @param what Текстовое описание ошибки.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit runtime_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::runtime_error(std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение для системных ошибок и сбоев подсистемы ввода-вывода.
///
/// Наследует `std::system_error` (с категорией `std::system_category()`) и `error_location`,
/// обеспечивая совместимость со стандартными кодами `std::errc` и сохраняя контекст вызова.
export
class system_error : public std::system_error, public error_location {
public:
  /// @brief Создаёт исключение из нативного кода ошибки ОС (`errno` или `GetLastError`/`WSAGetLastError`).
  /// @param code Нативный код ошибки операционной системы.
  /// @param what Текстовое описание контекста ошибки.
  /// @param loc Местоположение в исходном коде.
  system_error(
    int code,
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::system_error(code, std::system_category(), std::string(what))
    , error_location(loc) {
  }

  /// @brief Создаёт исключение из стандартного переносимого кода ошибки `std::errc`.
  /// @param ec Стандартный код ошибки.
  /// @param what Текстовое описание контекста ошибки.
  /// @param loc Местоположение в исходном коде.
  system_error(
    std::errc ec,
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::system_error(std::make_error_code(ec), std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение при истечении времени ожидания асинхронной операции.
///
/// Является специализацией `conserv::system_error` с кодом ошибки `std::errc::timed_out`.
export
class timeout_error : public system_error {
public:
  /// @brief Создаёт исключение таймаута.
  /// @param what Текстовое описание операции, превысившей время ожидания.
  /// @param loc Местоположение в исходном коде.
  explicit timeout_error(
    std::string_view what = "operation timed out",
    std::source_location loc = std::source_location::current()
  )
    : system_error(std::errc::timed_out, what, loc) {
  }
};


/// @brief Исключение при нарушении логических предусловий и контрактов API библиотеки.
///
/// Наследует `std::logic_error` и `error_location`.
export
class logic_error : public std::logic_error, public error_location {
public:
  /// @brief Создаёт логическое исключение.
  /// @param what Описание нарушенного контракта.
  /// @param loc Местоположение в исходном коде.
  explicit logic_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::logic_error(std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение при передаче некорректного аргумента в методы API библиотеки.
///
/// Наследует `std::invalid_argument` и `error_location`, обеспечивая совместимость
/// со стандартной иерархией исключений и сохраняя место возникновения ошибки.
export
class invalid_argument : public std::invalid_argument, public error_location {
public:
  /// @brief Создаёт исключение некорректного аргумента.
  /// @param what Текстовое описание неверного аргумента.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit invalid_argument(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::invalid_argument(std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение при выходе индекса или ключа за допустимые пределы диапазона.
///
/// Наследует `std::out_of_range` и `error_location`, обеспечивая совместимость
/// со стандартной иерархией исключений и сохраняя местоположение возникновения ошибки.
export
class out_of_range : public std::out_of_range, public error_location {
public:
  /// @brief Создаёт исключение выхода за пределы допустимого диапазона.
  /// @param what Текстовое описание ошибки.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit out_of_range(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::out_of_range(std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение при превышении допустимых размеров буферов, заголовков или длины сообщения.
///
/// Наследует `std::length_error` и `error_location`, обеспечивая совместимость
/// со стандартной иерархией исключений и сохраняя место возникновения ошибки.
export
class length_error : public std::length_error, public error_location {
public:
  /// @brief Создаёт исключение превышения допустимого размера.
  /// @param what Текстовое описание нарушения ограничения размера.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit length_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : std::length_error(std::string(what))
    , error_location(loc) {
  }
};


/// @brief Исключение при кооперативной отмене асинхронной операции или задачи.
///
/// Выбрасывается примитивами ожидания (`sleep`, сетевыми потоками и др.), когда
/// связанный с корутиной `std::stop_token` переходит в состояние `stop_requested()`.
/// Наследует напрямую `std::exception` и `error_location`, чтобы не перехватываться
/// обработчиками системных ошибок `conserv::system_error`.
export
class cancelled_error : public std::exception, public error_location {
public:
  /// @brief Создаёт исключение отмены операции.
  /// @param loc Местоположение в исходном коде (по умолчанию подставляется компилятором).
  explicit cancelled_error(std::source_location loc = std::source_location::current()) noexcept
    : error_location(loc) {
  }

  /// @brief Возвращает описание причины отмены.
  const char* what() const noexcept override {
    return "operation cancelled";
  }
};


} // namespace conserv