module conserv.db.pg;

import std;
import conserv;
import conserv.io;
import conserv.db;
import conserv.codec;
import :auth;
import :wire;
import :connection;
import :connection_impl;
import :transaction;

namespace conserv::db::pg {
namespace {


std::int32_t read_be32(const std::byte* p) noexcept {
  std::array<std::byte, sizeof(std::uint32_t)> raw{};
  std::memcpy(raw.data(), p, sizeof(std::uint32_t));
  auto val = std::bit_cast<std::uint32_t>(raw);
  if constexpr (std::endian::native == std::endian::little) {
    val = std::byteswap(val);
  }
  return static_cast<std::int32_t>(val);
}


std::string_view read_cstring(std::span<const std::byte>& cursor) {
  const auto* begin = reinterpret_cast<const char*>(cursor.data());
  const auto* end = begin + cursor.size();
  const auto* nul = std::find(begin, end, '\0');
  if (nul == end) {
    throw db::database_error("malformed PostgreSQL protocol message: missing null terminator");
  }
  const auto len = static_cast<std::size_t>(nul - begin);
  cursor = cursor.subspan(len + 1);
  return std::string_view(begin, len);
}


std::string compute_md5_password(
  std::string_view user,
  std::string_view password,
  std::span<const std::byte, 4> salt
) {
  crypto::md5::hasher inner;
  inner.update(password);
  inner.update(user);
  const std::string inner_hex = codec::hex::encode(inner.finalize());

  crypto::md5::hasher outer;
  outer.update(inner_hex);
  outer.update(salt);
  return "md5" + codec::hex::encode(outer.finalize());
}


void handle_async_notification(detail::connection_impl& state, const detail::backend_message& msg) {
  if (msg.tag == 'S') {
    // ParameterStatus: name\0value\0
    auto cursor = msg.payload;
    const auto key = read_cstring(cursor);
    const auto val = read_cstring(cursor);
    state.server_params.insert_or_assign(std::string(key), std::string(val));
  } else if (msg.tag == 'K') {
    // BackendKeyData: pid(4) + secret(4)
    if (msg.payload.size() >= 8) {
      state.backend_pid = read_be32(msg.payload.data());
      state.backend_secret = read_be32(msg.payload.data() + 4);
    }
  } else if (msg.tag == 'N') {
    // NoticeResponse — информационное предупреждение от сервера, игнорируем
  }
}


awaitable<void> drain_until_ready(detail::connection_impl& state) {
  while (true) {
    const auto msg = co_await state.channel.read_message();
    if (msg.tag == 'Z') {
      if (!msg.payload.empty()) {
        state.transaction_status = static_cast<detail::tx_status>(static_cast<char>(msg.payload[0]));
      }
      co_return;
    }
    handle_async_notification(state, msg);
  }
}


awaitable<void> perform_handshake(detail::connection_impl& state, const connection_config& cfg) {
  co_await state.channel.write_startup(cfg.user, cfg.database, cfg.application_name);
  co_await state.channel.flush();

  std::optional<detail::scram_client> scram;

  while (true) {
    const auto msg = co_await state.channel.read_message();

    if (msg.tag == 'E') {
      detail::throw_pg_error_response(msg.payload);
    }

    if (msg.tag == 'Z') {
      if (!msg.payload.empty()) {
        state.transaction_status = static_cast<detail::tx_status>(static_cast<char>(msg.payload[0]));
      }
      co_return;
    }

    if (msg.tag == 'R') {
      if (msg.payload.size() < 4) {
        throw db::database_error("malformed AuthenticationRequest from PostgreSQL");
      }
      const std::int32_t auth_type = read_be32(msg.payload.data());
      const auto auth_data = msg.payload.subspan(4);

      switch (auth_type) {
        case 0: // AuthenticationOk
          break;
        case 3: // AuthenticationCleartextPassword
          co_await state.channel.write_password_message(cfg.password);
          co_await state.channel.flush();
          break;
        case 5: { // AuthenticationMD5Password (4-byte salt)
          if (auth_data.size() < 4) {
            throw db::database_error("invalid MD5 salt in PostgreSQL authentication");
          }
          std::array<std::byte, 4> salt{};
          std::memcpy(salt.data(), auth_data.data(), 4);
          const std::string md5_hash = compute_md5_password(cfg.user, cfg.password, salt);
          co_await state.channel.write_password_message(md5_hash);
          co_await state.channel.flush();
          break;
        }
        case 10: { // AuthenticationSASL (список поддерживаемых механизмов, завершённый '\0')
          auto cursor = auth_data;
          bool supports_scram = false;
          while (!cursor.empty() && cursor[0] != std::byte{0}) {
            const auto mech = read_cstring(cursor);
            if (mech == "SCRAM-SHA-256") {
              supports_scram = true;
            }
          }
          if (!supports_scram) {
            throw db::database_error("PostgreSQL server requires unsupported SASL mechanism");
          }
          scram.emplace(cfg.password);
          co_await state.channel.write_sasl_initial("SCRAM-SHA-256", scram->client_first_message());
          co_await state.channel.flush();
          break;
        }
        case 11: { // AuthenticationSASLContinue
          if (!scram) {
            throw db::database_error("unexpected SASLContinue message");
          }
          const std::string_view server_first(
            reinterpret_cast<const char*>(auth_data.data()),
            auth_data.size()
          );
          const std::string client_final = scram->process_server_first(server_first);
          co_await state.channel.write_sasl_response(client_final);
          co_await state.channel.flush();
          break;
        }
        case 12: { // AuthenticationSASLFinal
          if (!scram) {
            throw db::database_error("unexpected SASLFinal message");
          }
          const std::string_view server_final(
            reinterpret_cast<const char*>(auth_data.data()),
            auth_data.size()
          );
          scram->verify_server_final(server_final);
          break;
        }
        default:
          throw db::database_error(std::format("unsupported PostgreSQL authentication type: {}", auth_type));
      }
      continue;
    }

    handle_async_notification(state, msg);
  }
}


} // namespace


connection::connection(std::shared_ptr<detail::connection_impl> impl) noexcept
  : impl_(std::move(impl)) {
}


bool connection::is_healthy() const noexcept {
  return impl_ != nullptr &&
         !impl_->broken &&
         impl_->transaction_status == detail::tx_status::idle &&
         impl_->channel.is_healthy();
}


awaitable<connection> connection::connect(connection_config config) {
  auto stream = co_await with_timeout(
    io::tcp_stream::connect(config.host, config.port),
    config.connect_timeout
  );

  auto state = std::make_shared<detail::connection_impl>(
    std::move(stream),
    config.read_timeout,
    config.write_timeout
  );

  try {
    co_await with_timeout(perform_handshake(*state, config), config.connect_timeout);
  } catch (...) {
    state->broken = true;
    throw;
  }

  co_return connection(std::move(state));
}


awaitable<void> connection::close() {
  if (!impl_) {
    co_return;
  }

  if (!impl_->broken) {
    try {
      co_await impl_->channel.write_terminate();
      co_await impl_->channel.flush();
    } catch (...) {
      // Игнорируем сетевые ошибки при закрытии
    }
  }

  impl_->broken = true;
  impl_->channel.close();
  impl_.reset();
}


awaitable<std::uint64_t> connection::execute_raw(std::string_view sql, std::vector<db::value> params) {
  if (!impl_ || impl_->broken) {
    throw logic_error("cannot execute query on a closed or broken pg::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  co_return co_await execute_unlocked(sql, std::move(params));
}


awaitable<std::uint64_t> connection::execute_unlocked(std::string_view sql, std::vector<db::value> params) {
  auto& state = *impl_;

  try {
    const auto oids = detail::infer_param_oids(params);
    co_await state.channel.write_parse("", sql, oids);
    co_await state.channel.write_bind("", "", params);
    co_await state.channel.write_execute("", 0);
    co_await state.channel.write_sync();
    co_await state.channel.flush();

    std::uint64_t affected = 0;
    std::optional<std::vector<std::byte>> saved_error;

    while (true) {
      const auto msg = co_await state.channel.read_message();
      switch (msg.tag) {
        case '1': // ParseComplete
        case '2': // BindComplete
        case 'n': // NoData
        case 'D': // DataRow (если в execute передали SELECT)
          break;
        case 'C': // CommandComplete
          affected = detail::parse_command_complete(msg.payload);
          break;
        case 'E': // ErrorResponse — сохраняем тело ошибки и ждём ReadyForQuery ('Z')
          saved_error.emplace(msg.payload.begin(), msg.payload.end());
          break;
        case 'Z': // ReadyForQuery
          if (!msg.payload.empty()) {
            state.transaction_status = static_cast<detail::tx_status>(static_cast<char>(msg.payload[0]));
          }
          if (saved_error.has_value()) {
            detail::throw_pg_error_response(*saved_error);
          }
          co_return affected;
        default:
          handle_async_notification(state, msg);
          break;
      }
    }
  } catch (const db::database_error&) {
    throw;
  } catch (...) {
    state.broken = true;
    throw;
  }
}


awaitable<std::vector<db::row>> connection::query_raw(std::string_view sql, std::vector<db::value> params) {
  if (!impl_ || impl_->broken) {
    throw logic_error("cannot query on a closed or broken pg::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  co_return co_await query_unlocked(sql, std::move(params));
}


awaitable<std::vector<db::row>> connection::query_unlocked(std::string_view sql, std::vector<db::value> params) {
  auto& state = *impl_;

  try {
    const auto oids = detail::infer_param_oids(params);
    co_await state.channel.write_parse("", sql, oids);
    co_await state.channel.write_bind("", "", params);
    co_await state.channel.write_describe('P', "");
    co_await state.channel.write_execute("", 0);
    co_await state.channel.write_sync();
    co_await state.channel.flush();

    std::vector<detail::column_meta> columns;
    db::row::column_names_ptr col_names;
    std::vector<db::row> rows;
    std::optional<std::vector<std::byte>> saved_error;

    while (true) {
      const auto msg = co_await state.channel.read_message();
      switch (msg.tag) {
        case '1': // ParseComplete
        case '2': // BindComplete
        case 'n': // NoData
        case 'C': // CommandComplete
          break;
        case 'T': { // RowDescription
          columns = detail::parse_row_description(msg.payload);
          auto names = std::make_shared<std::vector<std::string>>();
          names->reserve(columns.size());
          for (const auto& col : columns) {
            names->push_back(col.name);
          }
          col_names = std::move(names);
          break;
        }
        case 'D': // DataRow
          rows.push_back(detail::parse_data_row(msg.payload, columns, col_names));
          break;
        case 'E': // ErrorResponse
          saved_error.emplace(msg.payload.begin(), msg.payload.end());
          break;
        case 'Z': // ReadyForQuery
          if (!msg.payload.empty()) {
            state.transaction_status = static_cast<detail::tx_status>(static_cast<char>(msg.payload[0]));
          }
          if (saved_error.has_value()) {
            detail::throw_pg_error_response(*saved_error);
          }
          co_return rows;
        default:
          handle_async_notification(state, msg);
          break;
      }
    }
  } catch (const db::database_error&) {
    throw;
  } catch (...) {
    state.broken = true;
    throw;
  }
}


generator<db::row> connection::stream_raw(std::string sql, std::vector<db::value> params) {
  if (!impl_ || impl_->broken) {
    throw logic_error("cannot stream on a closed or broken pg::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  auto gen = stream_unlocked(std::move(sql), std::move(params));
  while (auto r = co_await gen.next()) {
    co_yield std::move(*r);
  }
}


generator<db::row> connection::stream_unlocked(std::string sql, std::vector<db::value> params) {
  auto state_ptr = impl_;
  auto& state = *state_ptr;
  constexpr std::int32_t batch_size = 64;

  // Если генератор разрушили до полного чтения, помечаем соединение как требующее сброса
  bool portal_finished = false;
  scope_exit guard_portal([state_ptr, &portal_finished]() noexcept {
    if (!portal_finished && state_ptr) {
      state_ptr->broken = true;
    }
  });

  std::vector<detail::column_meta> columns;
  db::row::column_names_ptr col_names;

  try {
    const auto oids = detail::infer_param_oids(params);
    co_await state.channel.write_parse("", sql, oids);
    co_await state.channel.write_bind("", "", params);
    co_await state.channel.write_describe('P', "");
    co_await state.channel.write_execute("", batch_size);
    co_await state.channel.write_flush(); // Отправляем без Sync, чтобы портал остался открытым!
    co_await state.channel.flush();

    while (true) {
      std::vector<db::row> batch;
      batch.reserve(static_cast<std::size_t>(batch_size));
      bool suspended = false;
      bool completed = false;
      std::optional<std::vector<std::byte>> saved_error;

      while (!suspended && !completed) {
        const auto msg = co_await state.channel.read_message();
        switch (msg.tag) {
          case '1': // ParseComplete
          case '2': // BindComplete
          case 'n': // NoData
            break;
          case 'T': { // RowDescription
            columns = detail::parse_row_description(msg.payload);
            auto names = std::make_shared<std::vector<std::string>>();
            names->reserve(columns.size());
            for (const auto& col : columns) {
              names->push_back(col.name);
            }
            col_names = std::move(names);
            break;
          }
          case 'D': // DataRow
            batch.push_back(detail::parse_data_row(msg.payload, columns, col_names));
            break;
          case 's': // PortalSuspended — сервер отдал batch_size строк и ждёт следующий Execute
            suspended = true;
            break;
          case 'C': // CommandComplete — все строки портала исчерпаны
            completed = true;
            break;
          case 'E': // ErrorResponse
            saved_error.emplace(msg.payload.begin(), msg.payload.end());
            co_await state.channel.write_sync();
            co_await state.channel.flush();
            co_await drain_until_ready(state);
            portal_finished = true;
            detail::throw_pg_error_response(*saved_error);
          default:
            handle_async_notification(state, msg);
            break;
        }
      }

      for (auto& r : batch) {
        co_yield std::move(r);
      }

      if (completed) {
        co_await state.channel.write_close('P', "");
        co_await state.channel.write_sync();
        co_await state.channel.flush();
        co_await drain_until_ready(state);
        portal_finished = true;
        co_return;
      }

      // Запрашиваем следующую порцию строк из открытого портала
      co_await state.channel.write_execute("", batch_size);
      co_await state.channel.write_flush();
      co_await state.channel.flush();
    }
  } catch (const db::database_error&) {
    throw;
  } catch (...) {
    state.broken = true;
    throw;
  }
}


awaitable<transaction> connection::begin(isolation_level level, bool read_only) {
  if (!impl_ || impl_->broken) {
    throw logic_error("cannot begin transaction on a closed or broken pg::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();

  std::string_view sql = "BEGIN ISOLATION LEVEL READ COMMITTED";
  switch (level) {
    case isolation_level::read_committed:
      sql = read_only ? "BEGIN ISOLATION LEVEL READ COMMITTED READ ONLY"
                      : "BEGIN ISOLATION LEVEL READ COMMITTED";
      break;
    case isolation_level::repeatable_read:
      sql = read_only ? "BEGIN ISOLATION LEVEL REPEATABLE READ READ ONLY"
                      : "BEGIN ISOLATION LEVEL REPEATABLE READ";
      break;
    case isolation_level::serializable:
      sql = read_only ? "BEGIN ISOLATION LEVEL SERIALIZABLE READ ONLY"
                      : "BEGIN ISOLATION LEVEL SERIALIZABLE";
      break;
  }

  co_await execute_unlocked(sql, {});
  co_return transaction(impl_, std::move(guard));
}


} // namespace conserv::db::pg
