export module conserv.db:query_ops;

import std;
import conserv;
import :row;
import :value;


namespace conserv::db {


/// @brief CRTP-миксин, предоставляющий высокоуровневый API выполнения SQL-запросов
///        (`execute`, `query`, `query_one`, `query_as`, `query_one_as`, `stream`, `stream_as`)
///        поверх трёх базовых примитивов драйвера (`execute_raw`, `query_raw`, `stream_raw`).
///
/// Класс-наследник `Derived` должен реализовать (и при необходимости открыть для `query_ops<Derived>`
/// через `friend class conserv::db::query_ops<Derived>;`) три метода:
/// - `awaitable<std::uint64_t> execute_raw(std::string_view sql, std::vector<value> params)`
/// - `awaitable<std::vector<row>> query_raw(std::string_view sql, std::vector<value> params)`
/// - `generator<row*> stream_raw(std::string sql, std::vector<value> params)`
///
/// @tparam Derived Конкретный класс соединения, транзакции или арендованного соединения из пула.
export
template <typename Derived>
class query_ops {
public:
  /// @brief Выполняет SQL-запрос без возврата строк (`INSERT`, `UPDATE`, `DELETE`, DDL).
  /// @tparam Args Типы параметров запроса (поддерживают `db::to_value`).
  /// @param sql Текст SQL-запроса с плейсхолдерами СУБД.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Количество затронутых, вставленных или удалённых строк.
  template <typename... Args>
  awaitable<std::uint64_t> execute(std::string_view sql, Args&&... args) {
    return self().execute_raw(sql, pack_values(std::forward<Args>(args)...));
  }

  /// @brief Выполняет `SELECT`-запрос и возвращает все найденные строки в виде `std::vector<db::row>`.
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Вектор строк результата `std::vector<db::row>`.
  template <typename... Args>
  awaitable<std::vector<row>> query(std::string_view sql, Args&&... args) {
    return self().query_raw(sql, pack_values(std::forward<Args>(args)...));
  }

  /// @brief Выполняет `SELECT`-запрос и возвращает первую строку результата либо `std::nullopt`.
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Первая строка результата или `std::nullopt`, если выборка пуста.
  template <typename... Args>
  awaitable<std::optional<row>> query_one(std::string_view sql, Args&&... args) {
    auto rows = co_await self().query_raw(sql, pack_values(std::forward<Args>(args)...));
    if (rows.empty()) {
      co_return std::nullopt;
    }
    co_return std::move(rows.front());
  }

  /// @brief Выполняет `SELECT`-запрос и преобразует каждую строку в объект `T` через `db::from_row<T>`.
  /// @tparam T Целевой тип структуры или модели (`db::mappable_row`).
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Вектор преобразованных объектов `std::vector<T>`.
  template <mappable_row T, typename... Args>
  awaitable<std::vector<std::remove_cvref_t<T>>> query_as(std::string_view sql, Args&&... args) {
    auto rows = co_await self().query_raw(sql, pack_values(std::forward<Args>(args)...));
    std::vector<std::remove_cvref_t<T>> out;
    out.reserve(rows.size());
    for (const auto& r : rows) {
      out.push_back(r.template as<T>());
    }
    co_return out;
  }

  /// @brief Выполняет `SELECT`-запрос и возвращает первую строку, преобразованную в `T`, либо `std::nullopt`.
  /// @tparam T Целевой тип структуры или модели (`db::mappable_row`).
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Преобразованный объект `T` или `std::nullopt`, если выборка пуста.
  template <mappable_row T, typename... Args>
  awaitable<std::optional<std::remove_cvref_t<T>>> query_one_as(std::string_view sql, Args&&... args) {
    auto opt = co_await query_one(sql, std::forward<Args>(args)...);
    if (!opt.has_value()) {
      co_return std::nullopt;
    }
    co_return opt->template as<T>();
  }

  /// @brief Потоково считывает результаты `SELECT`-запроса через асинхронный генератор `conserv::generator<row*>`.
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса (принимается по значению для сохранения времени жизни в генераторе).
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Асинхронный генератор строк `conserv::generator<row*>`.
  template <typename... Args>
  generator<row*> stream(std::string sql, Args&&... args) {
    return self().stream_raw(std::move(sql), pack_values(std::forward<Args>(args)...));
  }

  /// @brief Потоково считывает результаты `SELECT`-запроса и преобразует каждую строку в объект `T`.
  /// @tparam T Целевой тип структуры или модели (`db::mappable_row`).
  /// @tparam Args Типы параметров запроса.
  /// @param sql Текст SQL-запроса.
  /// @param args Аргументы для привязки к параметрам запроса.
  /// @return Асинхронный генератор объектов `conserv::generator<T>`.
  template <mappable_row T, typename... Args>
  generator<std::remove_cvref_t<T>> stream_as(std::string sql, Args&&... args) {
    auto gen = self().stream_raw(std::move(sql), pack_values(std::forward<Args>(args)...));
    while (auto r = co_await gen.next()) {
      co_yield r->template as<T>();
    }
  }

private:
  Derived& self() noexcept {
    return static_cast<Derived&>(*this);
  }
};


} // namespace conserv::db
