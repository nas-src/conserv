export module conserv:sleep;

import std;
import :awaitable;


namespace conserv {


/// @brief Асинхронно приостанавливает текущую корутину на заданный интервал времени.
///
/// Поддерживает кооперативную отмену через `std::stop_token` родительской корутины.
/// При передаче нулевой или отрицательной длительности (`ms <= 0ms`) не создаёт
/// системный таймер, а ставит корутину в конец очереди готовых задач (`yield`),
/// предварительно проверяя запрос на отмену и наличие активного `event_loop`.
///
/// @param ms Длительность ожидания в миллисекундах.
/// @return Объект ожидания `awaitable<void>`.
/// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
/// @throws conserv::logic_error Если ожидание выполняется вне активного цикла событий `event_loop::run()`.
///
/// @code
/// conserv::task delayed_log() {
///   using namespace std::chrono_literals;
///   co_await conserv::sleep(250ms);
/// }
/// @endcode
export
awaitable<void> sleep(std::chrono::milliseconds ms);


} // namespace conserv
