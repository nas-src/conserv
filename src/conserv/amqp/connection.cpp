module conserv.amqp;

import std;
import conserv;
import conserv.io;
import :error;
import :types;
import :frame;
import :state;
import :channel;
import :connection;


namespace conserv::amqp {
namespace {


std::string build_sasl_plain_response(std::string_view username, std::string_view password) {
  std::string out;
  out.reserve(username.size() + password.size() + 2);
  out.push_back('\0');
  out.append(username);
  out.push_back('\0');
  out.append(password);
  return out;
}


void expect_method(
  const detail::raw_frame& frame,
  std::uint16_t expected_channel,
  detail::class_id expected_cid,
  std::uint16_t expected_mid,
  detail::byte_reader& out_args
) {
  if (frame.channel != expected_channel || frame.type != detail::frame_type::method) {
    throw amqp_error(501, "unexpected AMQP frame during handshake");
  }
  out_args = detail::byte_reader(frame.payload);
  const auto cid = static_cast<detail::class_id>(out_args.read_u16());
  const std::uint16_t mid = out_args.read_u16();

  if (cid == detail::class_id::connection && mid == 50) {
    const std::uint16_t code = out_args.read_u16();
    const std::string text = out_args.read_shortstr();
    if (code == 403 || code == 530) {
      throw authentication_error(code, text);
    }
    throw amqp_error(code, text);
  }

  if (cid != expected_cid || mid != expected_mid) {
    throw amqp_error(
      501,
      std::format(
        "unexpected AMQP method ({}, {}) during handshake, expected ({}, {})",
        static_cast<std::uint16_t>(cid),
        mid,
        static_cast<std::uint16_t>(expected_cid),
        expected_mid
      )
    );
  }
}


} // namespace


connection::connection(std::shared_ptr<detail::connection_state> state) noexcept
  : state_(std::move(state)) {
}


connection::~connection() {
  if (state_ && state_->is_open()) {
    state_->fail_connection(std::make_exception_ptr(connection_closed_error(200, "Connection destroyed")));
  }
}


connection::connection(connection&& rhs) noexcept
  : state_(std::move(rhs.state_)) {
}


connection& connection::operator=(connection&& rhs) noexcept {
  if (this != &rhs) {
    if (state_ && state_->is_open()) {
      state_->fail_connection(std::make_exception_ptr(connection_closed_error(200, "Connection replaced")));
    }
    state_ = std::move(rhs.state_);
  }
  return *this;
}


bool connection::is_open() const noexcept {
  return state_ != nullptr && state_->is_open();
}


std::uint32_t connection::frame_max() const noexcept {
  return state_ ? state_->frame_max() : 0;
}


std::chrono::seconds connection::heartbeat_interval() const noexcept {
  return state_ ? state_->heartbeat() : std::chrono::seconds{0};
}


awaitable<connection> connection::connect(connection_options opts) {
  auto connect_coro = [&]() -> awaitable<io::tcp_stream> {
    if (opts.connect_timeout.count() > 0) {
      co_return co_await with_timeout(
        io::tcp_stream::connect(opts.host, opts.port),
        opts.connect_timeout
      );
    }
    co_return co_await io::tcp_stream::connect(opts.host, opts.port);
  };

  io::tcp_stream stream = co_await connect_coro();
  auto state = std::make_shared<detail::connection_state>(
    std::move(stream),
    opts.frame_max,
    opts.heartbeat,
    opts.connect_timeout,
    opts.write_timeout,
    opts.rpc_timeout,
    opts.read_timeout
  );

  try {
    // 1. Отправляем заголовок протокола "AMQP\x00\x00\x09\x01"
    co_await state->send_raw(detail::protocol_header);

    // 2. Читаем Connection.Start (10, 10)
    const detail::raw_frame start_frame = co_await state->read_frame_direct();
    detail::byte_reader start_args({});
    expect_method(start_frame, 0, detail::class_id::connection, 10, start_args);
    (void)start_args.read_u8(); // version-major
    (void)start_args.read_u8(); // version-minor
    (void)start_args.read_table(); // server-properties
    const std::string mechanisms = start_args.read_longstr();
    if (mechanisms.find("PLAIN") == std::string::npos) {
      throw authentication_error(503, std::format("broker does not support PLAIN SASL (offered: {})", mechanisms));
    }

    // 3. Отправляем Connection.Start-Ok (10, 11)
    field_table client_props;
    client_props.emplace("product", field_value{"conserv.amqp"});
    client_props.emplace("platform", field_value{"C++23"});
    if (!opts.connection_name.empty()) {
      client_props.emplace("connection_name", field_value{opts.connection_name});
    }

    detail::byte_writer start_ok;
    start_ok.write_table(client_props);
    start_ok.write_shortstr("PLAIN");
    start_ok.write_longstr(build_sasl_plain_response(opts.username, opts.password));
    start_ok.write_shortstr("en_US");
    co_await state->send_method(0, detail::class_id::connection, 11, start_ok.data());

    // 4. Читаем Connection.Tune (10, 30)
    const detail::raw_frame tune_frame = co_await state->read_frame_direct();
    detail::byte_reader tune_args({});
    expect_method(tune_frame, 0, detail::class_id::connection, 30, tune_args);
    const std::uint16_t srv_channel_max = tune_args.read_u16();
    const std::uint32_t srv_frame_max   = tune_args.read_u32();
    const std::uint16_t srv_heartbeat   = tune_args.read_u16();

    auto negotiate_u16 = [](std::uint16_t client, std::uint16_t server) noexcept -> std::uint16_t {
      if (client == 0) return server;
      if (server == 0) return client;
      return std::min(client, server);
    };

    auto negotiate_u32 = [](std::uint32_t client, std::uint32_t server) noexcept -> std::uint32_t {
      if (client == 0) return server;
      if (server == 0) return client;
      return std::min(client, server);
    };

    const std::uint16_t neg_channel_max = negotiate_u16(opts.channel_max, srv_channel_max);
    const std::uint32_t neg_frame_max   = negotiate_u32(opts.frame_max, srv_frame_max);
    const std::uint16_t neg_heartbeat   = negotiate_u16(
      static_cast<std::uint16_t>(std::max<std::int64_t>(0, opts.heartbeat.count())),
      srv_heartbeat
    );

    state->set_negotiated(neg_channel_max, neg_frame_max, std::chrono::seconds{neg_heartbeat});

    // 5. Отправляем Connection.Tune-Ok (10, 31)
    detail::byte_writer tune_ok;
    tune_ok.write_u16(neg_channel_max);
    tune_ok.write_u32(neg_frame_max);
    tune_ok.write_u16(neg_heartbeat);
    co_await state->send_method(0, detail::class_id::connection, 31, tune_ok.data());

    // 6. Отправляем Connection.Open (10, 40)
    detail::byte_writer open_args;
    open_args.write_shortstr(opts.vhost);
    open_args.write_shortstr(""); // reserved-1
    open_args.write_bool(false);   // reserved-2
    co_await state->send_method(0, detail::class_id::connection, 40, open_args.data());

    // 7. Читаем Connection.Open-Ok (10, 41)
    const detail::raw_frame open_ok_frame = co_await state->read_frame_direct();
    detail::byte_reader open_ok_args({});
    expect_method(open_ok_frame, 0, detail::class_id::connection, 41, open_ok_args);

    // 8. Запускаем фоновые корутины чтения фреймов и отправки heartbeat
    state->start_background_loops();
    co_return connection(std::move(state));
  } catch (...) {
    state->fail_connection(std::current_exception());
    throw;
  }
}


awaitable<channel> connection::open_channel() {
  if (!state_ || !state_->is_open()) {
    throw connection_closed_error(200, "AMQP connection is closed");
  }

  auto ch_state = state_->allocate_channel();
  try {
    detail::byte_writer args;
    args.write_shortstr(""); // reserved-1
    co_await state_->send_method(ch_state->id(), detail::class_id::channel, 10, args.data()); // Channel.Open
    (void)co_await ch_state->wait_rpc_reply(static_cast<std::uint16_t>(detail::class_id::channel), 11); // Channel.Open-Ok
    co_return channel(state_, std::move(ch_state));
  } catch (...) {
    state_->release_channel(ch_state->id());
    throw;
  }
}


awaitable<void> connection::close(std::uint16_t reply_code, std::string_view reply_text) {
  if (state_) {
    co_await state_->close_gracefully(reply_code, reply_text);
  }
}


} // namespace conserv::amqp
