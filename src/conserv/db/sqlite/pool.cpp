module conserv.db.sqlite;

import std;
import conserv;
import conserv.db;
import :connection;
import :transaction;
import :pool;


namespace conserv::db::sqlite {


struct pooled_connection::state {
  pool_config             config;
  semaphore               slots;
  std::mutex              idle_mutex;
  std::vector<connection> idle;

  explicit state(pool_config cfg)
    : config(std::move(cfg))
    , slots(static_cast<std::ptrdiff_t>(
        (config.connection.path == ":memory:") ? 1 : std::max<std::size_t>(1, config.max_connections)
      )) {
  }
};


pooled_connection::pooled_connection(std::shared_ptr<state> pool_state, connection conn, semaphore_guard guard) noexcept
  : pool_state_(std::move(pool_state))
  , conn_(std::move(conn))
  , guard_(std::move(guard)) {
}


pooled_connection::~pooled_connection() {
  if (pool_state_ && conn_.has_value()) {
    std::lock_guard lock(pool_state_->idle_mutex);
    pool_state_->idle.push_back(std::move(*conn_));
  }
}


pool::pool(pool_config config)
  : state_(std::make_shared<state>(std::move(config))) {
}


awaitable<pooled_connection> pool::acquire() {
  auto guard = co_await state_->slots.acquire_scoped();

  {
    std::lock_guard lock(state_->idle_mutex);
    if (!state_->idle.empty()) {
      connection conn = std::move(state_->idle.back());
      state_->idle.pop_back();
      co_return pooled_connection(state_, std::move(conn), std::move(guard));
    }
  }

  connection fresh = co_await connection::open(state_->config.connection);
  co_return pooled_connection(state_, std::move(fresh), std::move(guard));
}


} // namespace conserv::db::sqlite
