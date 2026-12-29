export module conserv.db:error;

import std;
import conserv;


namespace conserv::db {


/// @brief Базовое исключение для всех ошибок работы с реляционными базами данных.
export
class database_error : public runtime_error {
public:
  using runtime_error::runtime_error;
};


/// @brief Исключение при несовпадении типов данных, неожиданном `NULL` или ошибке
///        декодирования значения при чтении из `db::row` / `type_codec<T>`.
export
class value_error : public database_error {
public:
  using database_error::database_error;
};


/// @brief Исключение при нарушении ограничений целостности БД (`UNIQUE`, `FOREIGN KEY`, `CHECK`, `NOT NULL`).
export
class constraint_error : public database_error {
public:
  using database_error::database_error;
};


} // namespace conserv::db