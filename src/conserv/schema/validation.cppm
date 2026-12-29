export module conserv.schema:validation;

import std;
import conserv;
import :error;


namespace conserv::schema {


/// @brief Проверяет числовое значение на попадание в закрытый интервал `[min, max]`.
export
template <typename T>
struct range_validator {
  T min;
  T max;

  template <typename U>
  std::optional<std::string> operator()(const U& val) const {
    if (val < min || val > max) {
      return std::format("value must be between {} and {}", min, max);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор диапазона `[min, max]` для числовых полей.
/// @param min Нижняя граница (включительно).
/// @param max Верхняя граница (включительно).
export
template <typename T>
constexpr range_validator<T> range(T min, T max) noexcept {
  return range_validator<T>{min, max};
}


/// @brief Проверяет, что число не меньше `min`.
export
template <typename T>
struct min_val_validator {
  T min;

  template <typename U>
  std::optional<std::string> operator()(const U& val) const {
    if (val < min) {
      return std::format("value must be >= {}", min);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор нижней границы `val >= min`.
/// @param min Минимально допустимое значение.
export
template <typename T>
constexpr min_val_validator<T> min_val(T min) noexcept {
  return min_val_validator<T>{min};
}


/// @brief Проверяет, что число не больше `max`.
export
template <typename T>
struct max_val_validator {
  T max;

  template <typename U>
  std::optional<std::string> operator()(const U& val) const {
    if (val > max) {
      return std::format("value must be <= {}", max);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор верхней границы `val <= max`.
/// @param max Максимально допустимое значение.
export
template <typename T>
constexpr max_val_validator<T> max_val(T max) noexcept {
  return max_val_validator<T>{max};
}


/// @brief Проверяет минимальную длину строки или контейнера (`val.size() >= min`).
export
struct min_len_validator {
  std::size_t min;

  template <typename Container>
  requires requires(const Container& c) { c.size(); }
  std::optional<std::string> operator()(const Container& c) const {
    if (c.size() < min) {
      return std::format("length must be at least {}", min);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор минимальной длины строки или коллекции (`c.size() >= min`).
/// @param min Минимально допустимое количество символов или элементов.
export
constexpr min_len_validator min_len(std::size_t min) noexcept {
  return min_len_validator{min};
}


/// @brief Проверяет максимальную длину строки или контейнера (`val.size() <= max`).
export
struct max_len_validator {
  std::size_t max;

  template <typename Container>
  requires requires(const Container& c) { c.size(); }
  std::optional<std::string> operator()(const Container& c) const {
    if (c.size() > max) {
      return std::format("length must be at most {}", max);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор максимальной длины строки или коллекции (`c.size() <= max`).
/// @param max Максимально допустимое количество символов или элементов.
export
constexpr max_len_validator max_len(std::size_t max) noexcept {
  return max_len_validator{max};
}


/// @brief Проверяет, что строка или контейнер не пусты (`!c.empty()`).
export
struct non_empty_validator {
  template <typename Container>
  requires requires(const Container& c) { c.empty(); }
  std::optional<std::string_view> operator()(const Container& c) const noexcept {
    if (c.empty()) {
      return "value must not be empty";
    }
    return std::nullopt;
  }
};

/// @brief Создаёт валидатор непустоты строки или коллекции (`!c.empty()`).
export
constexpr non_empty_validator non_empty() noexcept {
  return non_empty_validator{};
}


/// @brief Проверяет строку на соответствие регулярному выражению `std::regex`.
/// @note Поле `pattern` хранит невладеющий `std::string_view` — передавайте строковый литерал
///       или строку, время жизни которой превышает время жизни дескриптора.
export
struct regex_validator {
  std::string_view pattern;

  std::optional<std::string> operator()(std::string_view sv) const {
    std::regex re(pattern.begin(), pattern.end());
    if (!std::regex_match(sv.begin(), sv.end(), re)) {
      return std::format("value does not match pattern '{}'", pattern);
    }
    return std::nullopt;
  }
};


/// @brief Создаёт валидатор проверки строки по регулярному выражению `pattern`.
/// @param pattern Регулярное выражение (должно оставаться валидным на протяжении жизни дескриптора).
export
constexpr regex_validator regex(std::string_view pattern) noexcept {
  return regex_validator{pattern};
}


/// @brief Обёртка для пользовательского предиката с понятным сообщением об ошибке.
export
template <typename Pred>
struct custom_validator {
  Pred             pred;
  std::string_view message;

  template <typename T>
  std::optional<std::string_view> operator()(const T& val) const {
    if (!pred(val)) {
      return message;
    }
    return std::nullopt;
  }
};


/// @brief Оборачивает пользовательский предикат `pred` в валидатор поля с сообщением об ошибке `message`.
/// @tparam Pred Тип вызываемого объекта `bool(const Member&)`.
/// @param pred Функция или лямбда, возвращающая `true` для корректных значений.
/// @param message Текст ошибки в `field_validation_error::reason()` при возврате `false`.
export
template <typename Pred>
constexpr custom_validator<Pred> validate(Pred pred, std::string_view message = "custom validation failed") noexcept {
  return custom_validator<Pred>{std::move(pred), message};
}


} // namespace conserv::schema
