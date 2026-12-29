export module conserv.db.pg:connection_impl;

import std;
import conserv;
import conserv.io;
import :wire;


namespace conserv::db::pg::detail {


struct connection_impl {
  using server_params_map = std::unordered_map<
    std::string,
    std::string
  >;

  wire_channel      channel;
  semaphore         access_gate{1};
  std::int32_t      backend_pid = 0;
  std::int32_t      backend_secret = 0;
  tx_status         transaction_status = tx_status::idle;
  server_params_map server_params{};
  bool              broken = false;

  connection_impl(
    io::tcp_stream stream,
    std::chrono::milliseconds read_timeout,
    std::chrono::milliseconds write_timeout
  )
    : channel(std::move(stream), read_timeout, write_timeout) {
  }

  ~connection_impl() {
    channel.close();
  }
};


} // namespace conserv::db::pg::detail
