export module conserv:with_timeout;

import std;
import :awaitable;
import :error;
import :scope_exit;
import :event_loop_impl;


namespace conserv {
namespace detail {


struct timeout_context : timer_node {
  std::stop_source  source;
  std::atomic<bool> timed_out{false};
  std::atomic<bool> callback_finished{false};

  static void on_timer_fire(timer_node& base) noexcept {
    auto* self = static_cast<timeout_context*>(&base);
    self->timed_out.store(true, std::memory_order_release);
    self->source.request_stop();
    self->callback_finished.store(true, std::memory_order_release);
    self->callback_finished.notify_one();
  }
};


struct stop_forwarder {
  std::stop_source* target;

  void operator()() const noexcept {
    target->request_stop();
  }
};


} // namespace detail


/// @brief Выполняет асинхронную операцию `op` с ограничением по времени `timeout`.
///
/// Создаёт дочерний `std::stop_token`, связанный с родительским токеном отмены текущей корутины,
/// и планирует срабатывание таймера в активном цикле событий (`event_loop`).
/// - Если `timeout` истекает раньше завершения `op`, запрашивается отмена операции,
///   а при её прерывании выбрасывается `conserv::timeout_error`.
/// - Если до истечения таймаута срабатывает родительский токен отмены, пробрасывается
///   исходное исключение `conserv::cancelled_error`.
/// - При нормальном завершении `op` таймер гарантированно снимается без утечек ресурсов.
///
/// @tparam T Тип результата асинхронной операции `op` (включая `void`).
/// @param op Выполняемая корутина (`conserv::awaitable<T>`).
/// @param timeout Максимальное время ожидания завершения операции.
/// @return Результат выполнения `op` типа `T`.
/// @throws conserv::cancelled_error Если родительский токен отмены уже сработал или сработал во время ожидания.
/// @throws conserv::timeout_error Если `timeout <= 0` либо истекло отведённое время ожидания.
/// @throws conserv::logic_error Если корутина запущена вне активного цикла событий `event_loop::run()`.
///
/// @code
/// auto response = co_await conserv::with_timeout(
///   client.get("/slow-endpoint").perform(),
///   std::chrono::seconds{5}
/// );
/// @endcode
export
template <typename T>
awaitable<T> with_timeout(awaitable<T> op, std::chrono::milliseconds timeout) {
  const auto parent_token = co_await current_stop_token();
  if (parent_token.stop_requested()) {
    throw cancelled_error();
  }

  if (timeout <= std::chrono::milliseconds::zero()) {
    throw timeout_error();
  }

  auto& loop = detail::event_loop_impl::current();

  detail::timeout_context ctx;
  ctx.deadline = detail::timer_node::clock::now() + timeout;
  ctx.on_fire = &detail::timeout_context::on_timer_fire;

  std::optional<std::stop_callback<detail::stop_forwarder>> parent_hook;
  if (parent_token.stop_possible()) {
    parent_hook.emplace(parent_token, detail::stop_forwarder{&ctx.source});
  }

  if (!loop.arm_timer(ctx, {})) {
    detail::timeout_context::on_timer_fire(ctx);
  }

  scope_exit cleanup([&]() noexcept {
    parent_hook.reset();
    loop.release_timer(ctx);
    if (ctx.phase.load(std::memory_order_acquire) == detail::timer_node::phase::fired) {
      ctx.callback_finished.wait(false, std::memory_order_acquire);
    }
  });

  try {
    if constexpr (std::is_void_v<T>) {
      co_await with_stop_token(std::move(op), ctx.source.get_token());
      co_return;
    } else {
      co_return co_await with_stop_token(std::move(op), ctx.source.get_token());
    }
  } catch (const cancelled_error&) {
    if (parent_token.stop_requested()) {
      throw;
    }
    if (ctx.timed_out.load(std::memory_order_acquire)) {
      throw timeout_error();
    }
    throw;
  }
}


} // namespace conserv