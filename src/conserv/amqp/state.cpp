module conserv.amqp;

import std;
import conserv;
import conserv.io;
import :error;
import :types;
import :frame;
import :state;


namespace conserv::amqp::detail {


channel_state::channel_state(std::uint16_t id, std::chrono::milliseconds rpc_timeout) noexcept
  : id_(id)
  , rpc_timeout_(rpc_timeout) {
}


std::uint16_t channel_state::id() const noexcept {
  return id_;
}


bool channel_state::is_open() const noexcept {
  std::lock_guard lock(mutex_);
  return open_;
}


void channel_state::set_pending_consumer_capacity(std::size_t max_queue_size) {
  std::lock_guard lock(mutex_);
  if (!open_) {
    if (fatal_error_) {
      std::rethrow_exception(fatal_error_);
    }
    throw channel_closed_error(200, "Channel is closed");
  }
  if (rpc_waiter_ != nullptr) {
    throw logic_error("concurrent RPC operations on the same AMQP channel are not supported");
  }
  pending_consumer_capacity_ = max_queue_size;
}


void channel_state::fail_all(std::exception_ptr err) noexcept {
  std::shared_ptr<pending_rpc> rpc;
  std::unordered_map<std::string, std::shared_ptr<queue<delivery>>> active_consumers;
  {
    std::lock_guard lock(mutex_);
    if (!open_) {
      return;
    }
    open_ = false;
    if (!fatal_error_) {
      fatal_error_ = err;
    }
    rpc = std::exchange(rpc_waiter_, nullptr);
    active_consumers = std::exchange(consumers_, {});
    current_delivery_ = incoming_delivery_builder{};
  }

  if (rpc) {
    rpc->done.release(1);
  }
  for (auto& [tag, q] : active_consumers) {
    q->close();
  }
}


void channel_state::on_method(class_id cid, std::uint16_t method_id, std::span<const std::byte> args) {
  byte_reader r(args);

  // Channel.Close (20, 40)
  if (cid == class_id::channel && method_id == 40) {
    const std::uint16_t code = r.read_u16();
    const std::string text = r.read_shortstr();
    fail_all(std::make_exception_ptr(channel_closed_error(code, text)));
    return;
  }

  // Basic.Deliver (60, 60)
  if (cid == class_id::basic && method_id == 60) {
    bool unexpected = false;
    {
      std::lock_guard lock(mutex_);
      if (current_delivery_.active) {
        unexpected = true;
      } else {
        current_delivery_ = incoming_delivery_builder{};
        current_delivery_.active = true;
        current_delivery_.msg.consumer_tag = r.read_shortstr();
        current_delivery_.msg.delivery_tag = r.read_u64();
        current_delivery_.msg.redelivered = r.read_bool();
        current_delivery_.msg.exchange = r.read_shortstr();
        current_delivery_.msg.routing_key = r.read_shortstr();
      }
    }

    if (unexpected) {
      fail_all(std::make_exception_ptr(
        amqp_error(505, "unexpected Basic.Deliver while previous delivery incomplete")
      ));
    }
    return;
  }

  // Basic.Cancel (60, 30)
  if (cid == class_id::basic && method_id == 30) {
    const std::string tag = r.read_shortstr();
    std::shared_ptr<queue<delivery>> target_queue;
    {
      std::lock_guard lock(mutex_);
      if (auto it = consumers_.find(tag); it != consumers_.end()) {
        target_queue = std::move(it->second);
        consumers_.erase(it);
      }
    }
    if (target_queue) {
      target_queue->close();
    }
    return;
  }

  // Basic.Ack (60, 80) или Basic.Nack (60, 120)
  if (cid == class_id::basic && (method_id == 80 || method_id == 120)) {
    return;
  }

  // Ожидаемый ответ на синхронный RPC-вызов канала
  std::shared_ptr<pending_rpc> rpc_to_wake;
  {
    std::lock_guard lock(mutex_);
    if (rpc_waiter_ &&
        rpc_waiter_->expected_class == static_cast<std::uint16_t>(cid) &&
        rpc_waiter_->expected_method == method_id) {
      if (cid == class_id::basic && method_id == 21) {
        byte_reader tag_reader(args);
        std::string tag = tag_reader.read_shortstr();
        consumers_.insert_or_assign(
          std::move(tag),
          std::make_shared<queue<delivery>>(pending_consumer_capacity_)
        );
      }
      rpc_waiter_->reply_args.assign(args.begin(), args.end());
      rpc_waiter_->completed = true;
      rpc_to_wake = std::exchange(rpc_waiter_, nullptr);
    }
  }

  if (rpc_to_wake) {
    rpc_to_wake->done.release(1);
  }
}


void channel_state::on_header(std::span<const std::byte> payload) {
  std::optional<delivery> ready_msg;
  bool unexpected = false;

  {
    std::lock_guard lock(mutex_);
    if (!current_delivery_.active) {
      unexpected = true;
    } else {
      byte_reader r(payload);
      (void)r.read_u16();
      (void)r.read_u16();
      current_delivery_.expected_body_size = r.read_u64();
      current_delivery_.msg.properties = r.read_basic_properties();

      if (current_delivery_.expected_body_size == 0) {
        ready_msg.emplace(std::move(current_delivery_.msg));
        current_delivery_ = incoming_delivery_builder{};
      }
    }
  }

  if (unexpected) {
    fail_all(std::make_exception_ptr(amqp_error(505, "unexpected AMQP Content Header frame")));
    return;
  }

  if (ready_msg.has_value()) {
    dispatch_delivery(std::move(*ready_msg));
  }
}


void channel_state::on_body(std::span<const std::byte> payload) {
  std::optional<delivery> ready_msg;
  bool unexpected = false;
  bool oversized = false;

  {
    std::lock_guard lock(mutex_);
    if (!current_delivery_.active) {
      unexpected = true;
    } else if (
      payload.size() > current_delivery_.expected_body_size
      || current_delivery_.msg.body.size()
           > current_delivery_.expected_body_size - payload.size()
    ) {
      oversized = true;
    } else {
      current_delivery_.msg.body.append(
        reinterpret_cast<const char*>(payload.data()),
        payload.size()
      );

      if (current_delivery_.msg.body.size() == current_delivery_.expected_body_size) {
        ready_msg.emplace(std::move(current_delivery_.msg));
        current_delivery_ = incoming_delivery_builder{};
      }
    }
  }

  if (unexpected) {
    fail_all(std::make_exception_ptr(amqp_error(505, "unexpected AMQP Content Body frame")));
    return;
  }
  if (oversized) {
    fail_all(std::make_exception_ptr(amqp_error(505, "AMQP Content Body exceeds declared body size")));
    return;
  }

  if (ready_msg.has_value()) {
    dispatch_delivery(std::move(*ready_msg));
  }
}


awaitable<std::vector<std::byte>> channel_state::wait_rpc_reply(
  std::uint16_t expected_class,
  std::uint16_t expected_method
) {
  auto rpc = std::make_shared<pending_rpc>();
  rpc->expected_class = expected_class;
  rpc->expected_method = expected_method;

  {
    std::lock_guard lock(mutex_);
    if (!open_) {
      if (fatal_error_) std::rethrow_exception(fatal_error_);
      throw channel_closed_error(200, "Channel is closed");
    }
    if (rpc_waiter_ != nullptr) {
      throw logic_error("concurrent RPC operations on the same AMQP channel are not supported");
    }
    rpc_waiter_ = rpc;
  }

  scope_exit cleanup([&]() noexcept {
    std::lock_guard lock(mutex_);
    if (rpc_waiter_ == rpc) {
      rpc_waiter_.reset();
    }
  });

  if (rpc_timeout_.count() > 0) {
    co_await with_timeout(rpc->done.acquire(), rpc_timeout_);
  } else {
    co_await rpc->done.acquire();
  }

  {
    std::lock_guard lock(mutex_);
    if (!rpc->completed) {
      if (fatal_error_) std::rethrow_exception(fatal_error_);
      throw channel_closed_error(200, "Channel closed while awaiting RPC reply");
    }
  }

  co_return std::move(rpc->reply_args);
}


awaitable<std::optional<delivery>> channel_state::next_delivery(std::string_view consumer_tag) {
  std::shared_ptr<queue<delivery>> target_queue;
  {
    std::lock_guard lock(mutex_);
    if (auto it = consumers_.find(std::string(consumer_tag)); it != consumers_.end()) {
      target_queue = it->second;
    } else {
      if (fatal_error_) {
        std::rethrow_exception(fatal_error_);
      }
      co_return std::nullopt;
    }
  }

  auto msg = co_await target_queue->get();
  if (!msg.has_value()) {
    std::lock_guard lock(mutex_);
    if (fatal_error_) {
      std::rethrow_exception(fatal_error_);
    }
    co_return std::nullopt;
  }

  co_return msg;
}


void channel_state::cancel_consumer_local(std::string_view consumer_tag) {
  std::shared_ptr<queue<delivery>> target_queue;
  {
    std::lock_guard lock(mutex_);
    if (auto it = consumers_.find(std::string(consumer_tag)); it != consumers_.end()) {
      target_queue = std::move(it->second);
      consumers_.erase(it);
    }
  }
  if (target_queue) {
    target_queue->close();
  }
}


void channel_state::dispatch_delivery(delivery&& msg) {
  std::shared_ptr<queue<delivery>> target_queue;
  {
    std::lock_guard lock(mutex_);
    if (auto it = consumers_.find(msg.consumer_tag); it != consumers_.end()) {
      target_queue = it->second;
    }
  }
  if (target_queue && !target_queue->try_put(std::move(msg))) {
    fail_all(std::make_exception_ptr(
      amqp_error(503, "AMQP consumer delivery buffer overflow (max_queue_size exceeded)")
    ));
  }
}


connection_state::connection_state(
  io::tcp_stream stream,
  std::uint32_t frame_max,
  std::chrono::seconds heartbeat,
  std::chrono::milliseconds handshake_timeout,
  std::chrono::milliseconds write_timeout,
  std::chrono::milliseconds rpc_timeout,
  std::optional<std::chrono::milliseconds> custom_read_timeout
)
  : stream_(std::move(stream))
  , timed_stream_(stream_, handshake_timeout, handshake_timeout)
  , reader_(timed_stream_)
  , writer_(timed_stream_)
  , frame_max_(frame_max)
  , heartbeat_(heartbeat)
  , write_timeout_(write_timeout)
  , rpc_timeout_(rpc_timeout)
  , custom_read_timeout_(custom_read_timeout) {
}


bool connection_state::is_open() const noexcept {
  return open_.load(std::memory_order_acquire);
}


std::uint32_t connection_state::frame_max() const noexcept {
  return frame_max_;
}


std::chrono::seconds connection_state::heartbeat() const noexcept {
  return heartbeat_;
}


void connection_state::set_negotiated(std::uint16_t ch_max, std::uint32_t f_max, std::chrono::seconds hb) noexcept {
  channel_max_ = ch_max;
  frame_max_ = f_max;
  heartbeat_ = hb;

  const std::chrono::milliseconds effective_read_timeout =
    custom_read_timeout_.value_or(
      hb.count() > 0
        ? std::chrono::duration_cast<std::chrono::milliseconds>(hb * 2)
        : std::chrono::milliseconds{0}
    );
  timed_stream_ = io::timeout_rw_stream(stream_, effective_read_timeout, write_timeout_);
}


awaitable<void> connection_state::send_raw(std::span<const std::byte> bytes) {
  if (!is_open()) {
    std::lock_guard channels_lock(channels_mutex_);
    if (fatal_error_) {
      std::rethrow_exception(fatal_error_);
    }
    throw connection_closed_error(200, "AMQP connection is closed");
  }

  auto lock = co_await write_mutex_.lock_scoped();
  if (!is_open()) {
    std::lock_guard channels_lock(channels_mutex_);
    if (fatal_error_) {
      std::rethrow_exception(fatal_error_);
    }
    throw connection_closed_error(200, "AMQP connection is closed");
  }

  co_await writer_.write_all(bytes);
  co_await writer_.flush();
}


awaitable<void> connection_state::send_frame(
  frame_type type,
  std::uint16_t channel_id,
  std::span<const std::byte> payload
) {
  byte_writer w;
  encode_frame(w, type, channel_id, payload);
  co_await send_raw(w.data());
}


awaitable<void> connection_state::send_method(
  std::uint16_t channel_id,
  class_id cid,
  std::uint16_t method_id,
  std::span<const std::byte> args
) {
  byte_writer w;
  encode_method_frame(w, channel_id, cid, method_id, args);
  co_await send_raw(w.data());
}


awaitable<void> connection_state::flush_writer() {
  auto lock = co_await write_mutex_.lock_scoped();
  co_await writer_.flush();
}


awaitable<raw_frame> connection_state::read_frame_direct() {
  std::array<std::byte, 7> hdr{};
  co_await reader_.read_exact(hdr);

  byte_reader hr(hdr);
  raw_frame frame;
  frame.type = static_cast<frame_type>(hr.read_u8());
  frame.channel = hr.read_u16();
  const std::uint32_t size = hr.read_u32();

  if (frame_max_ > 0 && size > frame_max_) {
    throw amqp_error(501, std::format("AMQP frame size {} exceeds negotiated frame_max {}", size, frame_max_));
  }

  frame.payload.resize(size);
  if (size > 0) {
    co_await reader_.read_exact(frame.payload);
  }

  std::array<std::byte, 1> end_marker{};
  co_await reader_.read_exact(end_marker);
  if (end_marker[0] != frame_end_octet) {
    throw amqp_error(501, "invalid AMQP frame end octet (expected 0xCE)");
  }

  co_return frame;
}


void connection_state::start_background_loops() {
  auto self = shared_from_this();
  auto token = bg_stop_.get_token();
  auto& loop = event_loop::current();

  auto spawn_reader = [](std::shared_ptr<connection_state> st) -> task {
    co_await st->reader_loop();
  };
  loop.spawn(spawn_reader(self), token);

  if (heartbeat_.count() > 0) {
    auto spawn_hb = [](std::shared_ptr<connection_state> st) -> task {
      co_await st->heartbeat_loop();
    };
    loop.spawn(spawn_hb(self), token);
  }
}


void connection_state::fail_connection(std::exception_ptr err) noexcept {
  bool expected = true;
  if (!open_.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
    return;
  }

  std::unordered_map<std::uint16_t, std::shared_ptr<channel_state>> active_channels;
  std::exception_ptr stored_err;
  {
    std::lock_guard lock(channels_mutex_);
    if (!fatal_error_) {
      fatal_error_ = err;
    }
    stored_err = fatal_error_;
    active_channels = std::exchange(channels_, {});
  }

  bg_stop_.request_stop();
  close_ok_sem_.release(1);

  for (auto& [id, ch] : active_channels) {
    ch->fail_all(stored_err);
  }
  stream_.close();
}


std::shared_ptr<channel_state> connection_state::allocate_channel() {
  std::lock_guard lock(channels_mutex_);
  if (!is_open()) {
    if (fatal_error_) std::rethrow_exception(fatal_error_);
    throw connection_closed_error(200, "AMQP connection is closed");
  }

  const std::uint16_t max_id = (channel_max_ == 0) ? 65535 : channel_max_;
  for (std::uint32_t attempt = 0; attempt < max_id; ++attempt) {
    const std::uint16_t candidate = next_channel_id_;
    next_channel_id_ = (next_channel_id_ >= max_id) ? 1 : static_cast<std::uint16_t>(next_channel_id_ + 1);
    if (!channels_.contains(candidate)) {
      auto ch = std::make_shared<channel_state>(candidate, rpc_timeout_);
      channels_.emplace(candidate, ch);
      return ch;
    }
  }
  throw amqp_error(503, "maximum number of AMQP channels reached");
}


void connection_state::release_channel(std::uint16_t channel_id) noexcept {
  std::lock_guard lock(channels_mutex_);
  channels_.erase(channel_id);
}


awaitable<void> connection_state::close_gracefully(std::uint16_t reply_code, std::string_view reply_text) {
  if (!is_open()) {
    co_return;
  }

  try {
    byte_writer args;
    args.write_u16(reply_code);
    args.write_shortstr(reply_text);
    args.write_u16(0); // class-id
    args.write_u16(0); // method-id
    co_await send_method(0, class_id::connection, 50, args.data()); // Connection.Close

    co_await with_timeout(close_ok_sem_.acquire(), std::chrono::seconds{2});
  } catch (...) {
    // Игнорируем таймауты и сетевые обрывы при завершении
  }

  fail_connection(std::make_exception_ptr(connection_closed_error(reply_code, reply_text)));
}


awaitable<void> connection_state::reader_loop() {
  try {
    while (is_open()) {
      raw_frame frame = co_await read_frame_direct();

      if (frame.type == frame_type::heartbeat) {
        continue;
      }

      if (frame.channel == 0) {
        if (frame.type == frame_type::method) {
          byte_reader r(frame.payload);
          const auto cid = static_cast<class_id>(r.read_u16());
          const std::uint16_t mid = r.read_u16();

          // Connection.Close (10, 50)
          if (cid == class_id::connection && mid == 50) {
            const std::uint16_t code = r.read_u16();
            const std::string text = r.read_shortstr();
            try {
              co_await send_method(0, class_id::connection, 51); // Connection.Close-Ok
            } catch (...) {}
            fail_connection(std::make_exception_ptr(connection_closed_error(code, text)));
            co_return;
          }

          // Connection.Close-Ok (10, 51)
          if (cid == class_id::connection && mid == 51) {
            close_ok_sem_.release(1);
            fail_connection(std::make_exception_ptr(connection_closed_error(200, "Connection closed")));
            co_return;
          }
        }
        continue;
      }

      std::shared_ptr<channel_state> ch;
      {
        std::lock_guard lock(channels_mutex_);
        if (auto it = channels_.find(frame.channel); it != channels_.end()) {
          ch = it->second;
        }
      }
      if (!ch) {
        continue;
      }

      if (frame.type == frame_type::method) {
        byte_reader r(frame.payload);
        const auto cid = static_cast<class_id>(r.read_u16());
        const std::uint16_t mid = r.read_u16();
        const auto args = r.read_bytes(r.remaining());
        ch->on_method(cid, mid, args);

        if (cid == class_id::channel && mid == 40) {
          try {
            co_await send_method(frame.channel, class_id::channel, 41); // Channel.Close-Ok
          } catch (...) {}
          release_channel(frame.channel);
        }
      } else if (frame.type == frame_type::header) {
        ch->on_header(frame.payload);
      } else if (frame.type == frame_type::body) {
        ch->on_body(frame.payload);
      }
    }
  } catch (const cancelled_error&) {
    // Штатная остановка при закрытии соединения
  } catch (...) {
    fail_connection(std::current_exception());
  }
}


awaitable<void> connection_state::heartbeat_loop() {
  const auto interval = std::max(std::chrono::seconds{1}, heartbeat_ / 2);
  try {
    while (is_open()) {
      co_await sleep(interval);
      if (!is_open()) {
        break;
      }
      co_await send_frame(frame_type::heartbeat, 0, {});
    }
  } catch (...) {
    // Ошибки отправки heartbeat обработает reader_loop / fail_connection
  }
}


} // namespace conserv::amqp::detail

