export module conserv:with_stop_token;

import std;
import :awaitable;
import :task;


namespace conserv {


/// @brief Привязывает дополнительный `std::stop_token` к асинхронной операции `target`.
///
/// Если у текущей родительской корутины уже есть собственный `std::stop_token`,
/// оба токена автоматически объединяются: `target` получит запрос на отмену при
/// срабатывании **любого** из двух токенов (родительского или переданного `token`).
///
/// @tparam T Тип возвращаемого значения операции `target`.
/// @param target Асинхронная операция для запуска.
/// @param token Дополнительный токен отмены.
/// @return Новая корутина `awaitable<T>`, выполняющая `target` с привязанным токеном.
export
template <typename T>
awaitable<T> with_stop_token(awaitable<T> target, std::stop_token token) {
  auto parent_token = co_await current_stop_token();

  if (!parent_token.stop_possible()) {
    target.set_stop_token(std::move(token));
    co_return co_await std::move(target);
  }

  if (!token.stop_possible()) {
    target.set_stop_token(std::move(parent_token));
    co_return co_await std::move(target);
  }

  // Объединяем родительский и локальный токены через общий std::stop_source
  std::stop_source combined;
  auto request_stop = [&combined]() noexcept {
    combined.request_stop();
  };

  std::stop_callback cb_parent(parent_token, request_stop);
  std::stop_callback cb_local(token, request_stop);

  target.set_stop_token(combined.get_token());
  co_return co_await std::move(target);
}


/// @brief Привязывает корневой `std::stop_token` к фоновой задаче `task` перед передачей в `event_loop::spawn`.
///
/// Все вложенные `awaitable`-корутины, вызываемые внутри этой задачи, автоматически
/// унаследуют переданный токен отмены.
///
/// @param target Корневая задача для запуска.
/// @param token Токен отмены.
/// @return Задача `target` с установленным токеном отмены.
export
inline task with_stop_token(task target, std::stop_token token) {
  target.set_stop_token(std::move(token));
  return target;
}


} // namespace conserv