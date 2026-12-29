module conserv.amqp;

import std;
import conserv;
import :error;
import :types;
import :frame;
import :state;
import :channel;


namespace conserv::amqp {
namespace {


constexpr std::string_view to_string(exchange_type type) noexcept {
  switch (type) {
  case exchange_type::direct:  return "direct";
  case exchange_type::fanout:  return "fanout";
  case exchange_type::topic:   return "topic";
  case exchange_type::headers: return "headers";
  }
  return "direct";
}


} // namespace


channel::channel(
  std::shared_ptr<detail::connection_state> conn,
  std::shared_ptr<detail::channel_state> state
) noexcept
  : conn_(std::move(conn))
  , state_(std::move(state)) {
}


channel::~channel() {
  if (conn_ && state_) {
    state_->fail_all(std::make_exception_ptr(channel_closed_error(200, "Channel destroyed")));
    conn_->release_channel(state_->id());
  }
}


channel::channel(channel&& rhs) noexcept
  : conn_(std::move(rhs.conn_))
  , state_(std::move(rhs.state_)) {
}


channel& channel::operator=(channel&& rhs) noexcept {
  if (this != &rhs) {
    if (conn_ && state_) {
      state_->fail_all(std::make_exception_ptr(channel_closed_error(200, "Channel replaced")));
      conn_->release_channel(state_->id());
    }
    conn_ = std::move(rhs.conn_);
    state_ = std::move(rhs.state_);
  }
  return *this;
}


std::uint16_t channel::id() const noexcept {
  return state_ ? state_->id() : 0;
}


bool channel::is_open() const noexcept {
  return conn_ != nullptr && conn_->is_open() && state_ != nullptr && state_->is_open();
}


awaitable<void> channel::exchange_declare(const exchange_declare_options& opts) {
  detail::byte_writer args;
  args.write_u16(0); // ticket (deprecated)
  args.write_shortstr(opts.name);
  args.write_shortstr(to_string(opts.type));

  std::uint8_t flags = 0;
  if (opts.passive)     flags |= (1u << 0);
  if (opts.durable)     flags |= (1u << 1);
  if (opts.auto_delete) flags |= (1u << 2);
  if (opts.internal)    flags |= (1u << 3);
  // bit 4: nowait = false
  args.write_u8(flags);
  args.write_table(opts.arguments);

  co_await conn_->send_method(id(), detail::class_id::exchange, 10, args.data()); // Exchange.Declare
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::exchange), 11); // Exchange.Declare-Ok
}


awaitable<void> channel::exchange_delete(std::string_view name, bool if_unused) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(name);
  args.write_u8(if_unused ? 1u : 0u);

  co_await conn_->send_method(id(), detail::class_id::exchange, 20, args.data()); // Exchange.Delete
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::exchange), 21); // Exchange.Delete-Ok
}


awaitable<queue_info> channel::queue_declare(const queue_declare_options& opts) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(opts.name);

  std::uint8_t flags = 0;
  if (opts.passive)     flags |= (1u << 0);
  if (opts.durable)     flags |= (1u << 1);
  if (opts.exclusive)   flags |= (1u << 2);
  if (opts.auto_delete) flags |= (1u << 3);
  args.write_u8(flags);
  args.write_table(opts.arguments);

  co_await conn_->send_method(id(), detail::class_id::queue, 10, args.data()); // Queue.Declare
  const auto reply = co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::queue), 11); // Queue.Declare-Ok

  detail::byte_reader r(reply);
  queue_info info;
  info.name = r.read_shortstr();
  info.message_count = r.read_u32();
  info.consumer_count = r.read_u32();
  co_return info;
}


awaitable<void> channel::queue_bind(const queue_bind_options& opts) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(opts.queue);
  args.write_shortstr(opts.exchange);
  args.write_shortstr(opts.routing_key);
  args.write_u8(0); // nowait = false
  args.write_table(opts.arguments);

  co_await conn_->send_method(id(), detail::class_id::queue, 20, args.data()); // Queue.Bind
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::queue), 21); // Queue.Bind-Ok
}


awaitable<void> channel::queue_unbind(const queue_bind_options& opts) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(opts.queue);
  args.write_shortstr(opts.exchange);
  args.write_shortstr(opts.routing_key);
  args.write_table(opts.arguments);

  co_await conn_->send_method(id(), detail::class_id::queue, 50, args.data()); // Queue.Unbind
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::queue), 51); // Queue.Unbind-Ok
}


awaitable<std::uint32_t> channel::queue_purge(std::string_view queue) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(queue);
  args.write_u8(0); // nowait = false

  co_await conn_->send_method(id(), detail::class_id::queue, 30, args.data()); // Queue.Purge
  const auto reply = co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::queue), 31); // Queue.Purge-Ok

  detail::byte_reader r(reply);
  co_return r.read_u32();
}


awaitable<std::uint32_t> channel::queue_delete(
  std::string_view queue,
  bool if_unused,
  bool if_empty
) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(queue);

  std::uint8_t flags = 0;
  if (if_unused) flags |= (1u << 0);
  if (if_empty)  flags |= (1u << 1);
  args.write_u8(flags);

  co_await conn_->send_method(id(), detail::class_id::queue, 40, args.data()); // Queue.Delete
  const auto reply = co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::queue), 41); // Queue.Delete-Ok

  detail::byte_reader r(reply);
  co_return r.read_u32();
}


awaitable<void> channel::qos(const qos_options& opts) {
  detail::byte_writer args;
  args.write_u32(opts.prefetch_size);
  args.write_u16(opts.prefetch_count);
  args.write_bool(opts.global);

  co_await conn_->send_method(id(), detail::class_id::basic, 10, args.data()); // Basic.Qos
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::basic), 11); // Basic.Qos-Ok
}


awaitable<void> channel::confirm_select() {
  detail::byte_writer args;
  args.write_bool(false); // nowait = false

  co_await conn_->send_method(id(), detail::class_id::confirm, 10, args.data()); // Confirm.Select
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::confirm), 11); // Confirm.Select-Ok
}


awaitable<void> channel::publish(
  std::string_view exchange,
  std::string_view routing_key,
  std::span<const std::byte> body,
  const publish_options& opts
) {
  detail::byte_writer packet;

  // 1. Метод Basic.Publish (60, 40)
  detail::byte_writer method_args;
  method_args.write_u16(0); // ticket
  method_args.write_shortstr(exchange);
  method_args.write_shortstr(routing_key);
  std::uint8_t flags = 0;
  if (opts.mandatory) flags |= (1u << 0);
  if (opts.immediate) flags |= (1u << 1);
  method_args.write_u8(flags);
  encode_method_frame(packet, id(), detail::class_id::basic, 40, method_args.data());

  // 2. Content Header Frame (class_id = 60, weight = 0, body_size, properties)
  detail::byte_writer header_payload;
  header_payload.write_u16(static_cast<std::uint16_t>(detail::class_id::basic));
  header_payload.write_u16(0);
  header_payload.write_u64(body.size());
  header_payload.write_basic_properties(opts.properties);
  encode_frame(packet, detail::frame_type::header, id(), header_payload.data());

  // 3. Один или несколько Content Body Frames (разбиваем по max_payload, если тело > frame_max)
  const std::uint32_t fmax = conn_->frame_max();
  const std::size_t max_chunk = (fmax > 8) ? static_cast<std::size_t>(fmax - 8) : body.size();

  std::size_t offset = 0;
  while (offset < body.size()) {
    const std::size_t chunk_len = std::min(max_chunk, body.size() - offset);
    encode_frame(packet, detail::frame_type::body, id(), body.subspan(offset, chunk_len));
    offset += chunk_len;
  }

  // Отправляем весь пакет (Method + Header + Body) атомарно за одну операцию записи
  co_await conn_->send_raw(packet.data());
}


awaitable<void> channel::publish(
  std::string_view exchange,
  std::string_view routing_key,
  std::string_view body,
  const publish_options& opts
) {
  co_await publish(exchange, routing_key, std::as_bytes(std::span{body}), opts);
}


awaitable<void> channel::ack(std::uint64_t delivery_tag, bool multiple) {
  detail::byte_writer args;
  args.write_u64(delivery_tag);
  args.write_bool(multiple);
  co_await conn_->send_method(id(), detail::class_id::basic, 80, args.data()); // Basic.Ack
}


awaitable<void> channel::nack(std::uint64_t delivery_tag, bool multiple, bool requeue) {
  detail::byte_writer args;
  args.write_u64(delivery_tag);
  std::uint8_t flags = 0;
  if (multiple) flags |= (1u << 0);
  if (requeue)  flags |= (1u << 1);
  args.write_u8(flags);
  co_await conn_->send_method(id(), detail::class_id::basic, 120, args.data()); // Basic.Nack
}


awaitable<void> channel::reject(std::uint64_t delivery_tag, bool requeue) {
  detail::byte_writer args;
  args.write_u64(delivery_tag);
  args.write_bool(requeue);
  co_await conn_->send_method(id(), detail::class_id::basic, 90, args.data()); // Basic.Reject
}


awaitable<generator<delivery>> channel::consume(const consume_options& opts) {
  detail::byte_writer args;
  args.write_u16(0);
  args.write_shortstr(opts.queue);
  args.write_shortstr(opts.consumer_tag);

  std::uint8_t flags = 0;
  if (opts.no_local) {
    flags |= (1u << 0);
  }
  if (opts.no_ack) {
    flags |= (1u << 1);
  }
  if (opts.exclusive) {
    flags |= (1u << 2);
  }
  args.write_u8(flags);
  args.write_table(opts.arguments);

  state_->set_pending_consumer_capacity(opts.max_queue_size);
  co_await conn_->send_method(id(), detail::class_id::basic, 20, args.data()); // Basic.Consume
  const auto reply = co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::basic), 21); // Basic.Consume-Ok

  detail::byte_reader r(reply);
  std::string assigned_tag = r.read_shortstr();

  auto make_stream = [](std::shared_ptr<detail::channel_state> ch_state, std::string tag) -> generator<delivery> {
    while (auto msg = co_await ch_state->next_delivery(tag)) {
      co_yield std::move(*msg);
    }
  };

  co_return make_stream(state_, std::move(assigned_tag));
}


awaitable<void> channel::cancel(std::string_view consumer_tag) {
  detail::byte_writer args;
  args.write_shortstr(consumer_tag);
  args.write_u8(0); // nowait = false

  co_await conn_->send_method(id(), detail::class_id::basic, 30, args.data()); // Basic.Cancel
  (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::basic), 31); // Basic.Cancel-Ok
  state_->cancel_consumer_local(consumer_tag);
}


awaitable<void> channel::close(std::uint16_t reply_code, std::string_view reply_text) {
  if (!is_open()) {
    co_return;
  }

  try {
    detail::byte_writer args;
    args.write_u16(reply_code);
    args.write_shortstr(reply_text);
    args.write_u16(0);
    args.write_u16(0);
    co_await conn_->send_method(id(), detail::class_id::channel, 40, args.data()); // Channel.Close
    (void)co_await state_->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::channel), 41); // Channel.Close-Ok
  } catch (...) {
    // Игнорируем сетевые ошибки и таймауты при закрытии канала
  }

  state_->fail_all(std::make_exception_ptr(channel_closed_error(reply_code, reply_text)));
  conn_->release_channel(id());
}


} // namespace conserv::amqp

