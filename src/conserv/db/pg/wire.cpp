module conserv.db.pg;

import std;
import conserv;
import conserv.io;
import conserv.db;
import conserv.codec;
import :wire;


namespace conserv::db::pg::detail {
namespace {


// Разница между эпохой PostgreSQL (2000-01-01 00:00:00 UTC) и эпохой Unix (1970-01-01 00:00:00 UTC) в микросекундах
inline constexpr std::int64_t pg_epoch_offset_us = 946'684'800'000'000LL;


template <std::integral T>
T read_be(const std::byte* p) noexcept {
  using U = std::make_unsigned_t<T>;
  std::array<std::byte, sizeof(U)> raw{};
  std::memcpy(raw.data(), p, sizeof(U));
  U val = std::bit_cast<U>(raw);
  if constexpr (std::endian::native == std::endian::little) {
    val = std::byteswap(val);
  }
  return static_cast<T>(val);
}


template <std::integral T>
void append_be(std::vector<std::byte>& dst, T v) {
  using U = std::make_unsigned_t<T>;
  U val = static_cast<U>(v);
  if constexpr (std::endian::native == std::endian::little) {
    val = std::byteswap(val);
  }
  const auto raw = std::bit_cast<std::array<std::byte, sizeof(U)>>(val);
  dst.insert(dst.end(), raw.begin(), raw.end());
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


std::vector<std::byte> decode_pg_hex_bytea(std::string_view text) {
  // Формат PostgreSQL hex bytea: "\xDEADBEEF"
  if (text.size() >= 2 && text[0] == '\\' && text[1] == 'x') {
    if (auto decoded = codec::hex::decode(text.substr(2))) {
      return std::move(*decoded);
    }
    throw db::value_error("invalid PostgreSQL hex bytea payload");
  }
  return std::vector<std::byte>(
    reinterpret_cast<const std::byte*>(text.data()),
    reinterpret_cast<const std::byte*>(text.data() + text.size())
  );
}


std::string format_binary_range_bound(std::span<const std::byte> elem_bytes, oid_t subtype_oid) {
  switch (subtype_oid) {
    case pg_oid::int4:
      if (elem_bytes.size() == 4) {
        return std::to_string(read_be<std::int32_t>(elem_bytes.data()));
      }
      break;
    case pg_oid::int8:
      if (elem_bytes.size() == 8) {
        return std::to_string(read_be<std::int64_t>(elem_bytes.data()));
      }
      break;
    case pg_oid::timestamp:
    case pg_oid::timestamptz:
      if (elem_bytes.size() == 8) {
        using namespace std::chrono;
        const std::int64_t pg_us = read_be<std::int64_t>(elem_bytes.data());
        const std::int64_t unix_us = pg_us + pg_epoch_offset_us;
        const auto tp = system_clock::time_point(microseconds{unix_us});
        const auto secs = floor<seconds>(tp);
        const auto rem_us = unix_us - duration_cast<microseconds>(secs.time_since_epoch()).count();
        return std::format(
          "\"{:%Y-%m-%d %H:%M:%S}.{:06}+00\"",
          secs,
          rem_us < 0 ? -rem_us : rem_us
        );
      }
      break;
    case pg_oid::date:
      if (elem_bytes.size() == 4) {
        using namespace std::chrono;
        constexpr std::int64_t pg_epoch_days = 10957;
        const year_month_day ymd{sys_days{days{static_cast<std::int64_t>(read_be<std::int32_t>(elem_bytes.data())) + pg_epoch_days}}};
        return std::format(
          "{:04}-{:02}-{:02}",
          static_cast<int>(ymd.year()),
          static_cast<unsigned>(ymd.month()),
          static_cast<unsigned>(ymd.day())
        );
      }
      break;
    default:
      break;
  }
  throw db::value_error("unsupported or malformed binary PostgreSQL range boundary");
}


template <typename T, typename DecodeFn>
std::any decode_typed_binary_range(std::span<const std::byte> field, DecodeFn&& decode_elem) {
  if (field.empty()) {
    throw db::value_error("empty binary payload for PostgreSQL range");
  }

  constexpr std::uint8_t k_range_empty  = 0x01;
  constexpr std::uint8_t k_range_lb_inc = 0x02;
  constexpr std::uint8_t k_range_ub_inc = 0x04;
  constexpr std::uint8_t k_range_lb_inf = 0x08;
  constexpr std::uint8_t k_range_ub_inf = 0x10;

  const auto flags = std::to_integer<std::uint8_t>(field[0]);
  if ((flags & k_range_empty) != 0) {
    return std::make_any<range<T>>(range<T>::empty());
  }

  auto cursor = field.subspan(1);
  std::optional<range_bound<T>> lower;
  std::optional<range_bound<T>> upper;

  if ((flags & k_range_lb_inf) == 0) {
    if (cursor.size() < 4) {
      throw db::value_error("truncated lower bound length in binary PostgreSQL range");
    }
    const std::int32_t lb_len = read_be<std::int32_t>(cursor.data());
    cursor = cursor.subspan(4);
    if (lb_len < 0 || cursor.size() < static_cast<std::size_t>(lb_len)) {
      throw db::value_error("invalid lower bound data in binary PostgreSQL range");
    }
    lower = range_bound<T>{
      .value = decode_elem(cursor.subspan(0, static_cast<std::size_t>(lb_len))),
      .type = (flags & k_range_lb_inc) != 0 ? bound_type::inclusive : bound_type::exclusive,
    };
    cursor = cursor.subspan(static_cast<std::size_t>(lb_len));
  }

  if ((flags & k_range_ub_inf) == 0) {
    if (cursor.size() < 4) {
      throw db::value_error("truncated upper bound length in binary PostgreSQL range");
    }
    const std::int32_t ub_len = read_be<std::int32_t>(cursor.data());
    cursor = cursor.subspan(4);
    if (ub_len < 0 || cursor.size() < static_cast<std::size_t>(ub_len)) {
      throw db::value_error("invalid upper bound data in binary PostgreSQL range");
    }
    upper = range_bound<T>{
      .value = decode_elem(cursor.subspan(0, static_cast<std::size_t>(ub_len))),
      .type = (flags & k_range_ub_inc) != 0 ? bound_type::inclusive : bound_type::exclusive,
    };
  }

  return std::make_any<range<T>>(range<T>(std::move(lower), std::move(upper)));
}

std::any decode_binary_array(std::span<const std::byte> field) {
  if (field.size() < 12) {
    throw db::value_error("truncated header in binary PostgreSQL array");
  }

  const std::int32_t ndim = read_be<std::int32_t>(field.data());
  const oid_t elem_oid = read_be<std::uint32_t>(field.data() + 8);
  auto cursor = field.subspan(12);

  std::vector<db::value> elements;
  if (ndim == 0) {
    return std::make_any<std::vector<db::value>>(std::move(elements));
  }
  if (ndim != 1) {
    throw db::value_error("multidimensional PostgreSQL arrays are not supported");
  }
  if (cursor.size() < 8) {
    throw db::value_error("truncated dimension header in binary PostgreSQL array");
  }

  const std::int32_t dim_size = read_be<std::int32_t>(cursor.data());
  cursor = cursor.subspan(8);

  const column_meta elem_meta{.name = {}, .type_oid = elem_oid, .format_code = 1};
  elements.reserve(static_cast<std::size_t>(std::max(0, dim_size)));

  for (std::int32_t i = 0; i < dim_size; ++i) {
    if (cursor.size() < 4) {
      throw db::value_error("truncated element length in binary PostgreSQL array");
    }
    const std::int32_t elem_len = read_be<std::int32_t>(cursor.data());
    cursor = cursor.subspan(4);

    if (elem_len < 0) {
      elements.emplace_back(nullptr);
      continue;
    }

    const auto ulen = static_cast<std::size_t>(elem_len);
    if (cursor.size() < ulen) {
      throw db::value_error("truncated element payload in binary PostgreSQL array");
    }

    db::value decode_field(std::span<const std::byte>, const column_meta&);
    elements.push_back(decode_field(cursor.subspan(0, ulen), elem_meta));
    cursor = cursor.subspan(ulen);
  }

  return std::make_any<std::vector<db::value>>(std::move(elements));
}


db::value decode_field(std::span<const std::byte> field, const column_meta& meta) {
  if (meta.format_code == 1) {
    // Бинарный формат PostgreSQL (network byte order / big-endian)
    switch (meta.type_oid) {
      case pg_oid::bool_type:
        if (field.size() == 1) {
          return field[0] != std::byte{0};
        }
        break;
      case pg_oid::int2:
        if (field.size() == 2) {
          return static_cast<std::int64_t>(read_be<std::int16_t>(field.data()));
        }
        break;
      case pg_oid::int4:
        if (field.size() == 4) {
          return static_cast<std::int64_t>(read_be<std::int32_t>(field.data()));
        }
        break;
      case pg_oid::int8:
        if (field.size() == 8) {
          return read_be<std::int64_t>(field.data());
        }
        break;
      case pg_oid::float4:
        if (field.size() == 4) {
          const std::uint32_t bits = read_be<std::uint32_t>(field.data());
          return static_cast<double>(std::bit_cast<float>(bits));
        }
        break;
      case pg_oid::float8:
        if (field.size() == 8) {
          const std::uint64_t bits = static_cast<std::uint64_t>(read_be<std::int64_t>(field.data()));
          return std::bit_cast<double>(bits);
        }
        break;
      case pg_oid::uuid:
        if (field.size() == conserv::uuid::byte_size) {
          conserv::uuid::bytes_type bytes{};
          std::memcpy(bytes.data(), field.data(), conserv::uuid::byte_size);
          return conserv::uuid{bytes};
        }
        break;
      case pg_oid::timestamp:
      case pg_oid::timestamptz:
        if (field.size() == 8) {
          const std::int64_t pg_us = read_be<std::int64_t>(field.data());
          const std::int64_t unix_us = pg_us + pg_epoch_offset_us;
          return std::chrono::system_clock::time_point(std::chrono::microseconds{unix_us});
        }
        break;
      case pg_oid::date:
        if (field.size() == 4) {
          using namespace std::chrono;
          constexpr std::int64_t pg_epoch_days = 10957;
          const std::int64_t unix_days = static_cast<std::int64_t>(read_be<std::int32_t>(field.data())) + pg_epoch_days;
          return year_month_day{sys_days{days{unix_days}}};
        }
        break;
      case pg_oid::bytea:
        return std::vector<std::byte>(field.begin(), field.end());
      case pg_oid::text:
      case pg_oid::varchar:
      case pg_oid::json:
        return std::string(reinterpret_cast<const char*>(field.data()), field.size());
      case pg_oid::jsonb:
        // В бинарном формате jsonb первый байт — номер версии (1), далее UTF-8 JSON
        if (!field.empty() && field[0] == std::byte{1}) {
          const auto json_span = field.subspan(1);
          return std::string(reinterpret_cast<const char*>(json_span.data()), json_span.size());
        }
        break;
      case pg_oid::int4range:
        return decode_typed_binary_range<std::int64_t>(field, [](std::span<const std::byte> b) {
          if (b.size() != 4) {
            throw db::value_error("invalid int4 range bound");
          }
          return static_cast<std::int64_t>(read_be<std::int32_t>(b.data()));
        });
      case pg_oid::int8range:
        return decode_typed_binary_range<std::int64_t>(field, [](std::span<const std::byte> b) {
          if (b.size() != 8) {
            throw db::value_error("invalid int8 range bound");
          }
          return read_be<std::int64_t>(b.data());
        });
      case pg_oid::tsrange:
      case pg_oid::tstzrange:
        return decode_typed_binary_range<std::chrono::system_clock::time_point>(field, [](std::span<const std::byte> b) {
          if (b.size() != 8) {
            throw db::value_error("invalid timestamp range bound");
          }
          const std::int64_t unix_us = read_be<std::int64_t>(b.data()) + pg_epoch_offset_us;
          return std::chrono::system_clock::time_point(std::chrono::microseconds{unix_us});
        });
      case pg_oid::daterange:
        return decode_typed_binary_range<std::chrono::year_month_day>(field, [](std::span<const std::byte> b) {
          if (b.size() != 4) {
            throw db::value_error("invalid date range bound");
          }
          using namespace std::chrono;
          constexpr std::int64_t pg_epoch_days = 10957;
          const std::int64_t unix_days = static_cast<std::int64_t>(read_be<std::int32_t>(b.data())) + pg_epoch_days;
          return year_month_day{sys_days{days{unix_days}}};
        });
      case pg_oid::bool_array:
      case pg_oid::bytea_array:
      case pg_oid::int2_array:
      case pg_oid::int4_array:
      case pg_oid::text_array:
      case pg_oid::varchar_array:
      case pg_oid::int8_array:
      case pg_oid::float4_array:
      case pg_oid::float8_array:
      case pg_oid::timestamp_array:
      case pg_oid::date_array:
      case pg_oid::timestamptz_array:
      case pg_oid::uuid_array:
        return decode_binary_array(field);
      default:
        break;
    }
    return std::vector<std::byte>(field.begin(), field.end());
  }

  // Текстовый формат PostgreSQL (format_code == 0)
  const std::string_view text(reinterpret_cast<const char*>(field.data()), field.size());
  switch (meta.type_oid) {
    case pg_oid::bool_type:
      return (text == "t" || text == "true" || text == "1");
    case pg_oid::int2:
    case pg_oid::int4:
    case pg_oid::int8: {
      std::int64_t val = 0;
      auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
      if (ec == std::errc{} && ptr == text.data() + text.size()) {
        return val;
      }
      return std::string(text);
    }
    case pg_oid::float4:
    case pg_oid::float8: {
      double val = 0.0;
      auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
      if (ec == std::errc{} && ptr == text.data() + text.size()) {
        return val;
      }
      return std::string(text);
    }
    case pg_oid::uuid:
      if (auto parsed = conserv::uuid::parse(text)) {
        return *parsed;
      }
      return std::string(text);
    case pg_oid::bytea:
      return decode_pg_hex_bytea(text);
    default:
      return std::string(text);
  }
}


} // namespace


wire_channel::wire_channel(
  io::tcp_stream stream,
  std::chrono::milliseconds read_timeout,
  std::chrono::milliseconds write_timeout
)
  : stream_(std::move(stream))
  , timed_stream_(stream_, read_timeout, write_timeout)
  , reader_(timed_stream_, 16 * 1024)
  , writer_(timed_stream_, 8 * 1024) {

  frame_buf_.reserve(4096);
}


awaitable<backend_message> wire_channel::read_message() {
  std::array<std::byte, 5> header{};
  co_await reader_.read_exact(header);

  const char tag = static_cast<char>(header[0]);
  const std::uint32_t msg_len = read_be<std::uint32_t>(header.data() + 1);
  if (msg_len < 4) {
    throw db::database_error("invalid PostgreSQL message length (< 4)");
  }

  const std::size_t payload_size = static_cast<std::size_t>(msg_len - 4);
  payload_buf_.resize(payload_size);

  if (payload_size > 0) {
    co_await reader_.read_exact(payload_buf_);
  }

  co_return backend_message{
    .tag = tag,
    .payload = std::span<const std::byte>{payload_buf_.data(), payload_size},
  };
}


awaitable<void> wire_channel::flush() {
  co_await writer_.flush();
}


bool wire_channel::is_healthy() const noexcept {
  return reader_.available() == 0 && stream_.is_alive();
}


void wire_channel::close() noexcept {
  stream_.close();
}


awaitable<void> wire_channel::write_startup(
  std::string_view user,
  std::string_view database,
  std::string_view app_name
) {
  frame_buf_.clear();
  buf_i32(196608); // Версия протокола 3.0 (3 << 16)

  buf_cstring("user");
  buf_cstring(user);
  buf_cstring("database");
  buf_cstring(database);
  buf_cstring("application_name");
  buf_cstring(app_name);
  buf_cstring("client_encoding");
  buf_cstring("UTF8");
  frame_buf_.push_back(std::byte{0});

  const auto total_len = static_cast<std::uint32_t>(4 + frame_buf_.size());
  std::array<std::byte, 4> len_bytes{
    static_cast<std::byte>((total_len >> 24) & 0xFFu),
    static_cast<std::byte>((total_len >> 16) & 0xFFu),
    static_cast<std::byte>((total_len >> 8) & 0xFFu),
    static_cast<std::byte>(total_len & 0xFFu)
  };

  co_await writer_.write_all(len_bytes);
  co_await writer_.write_all(frame_buf_);
  frame_buf_.clear();
}


awaitable<void> wire_channel::write_password_message(std::string_view payload) {
  frame_buf_.clear();
  buf_cstring(payload);
  co_await commit_frame_with_tag('p');
}


awaitable<void> wire_channel::write_sasl_initial(std::string_view mechanism, std::string_view initial_response) {
  frame_buf_.clear();
  buf_cstring(mechanism);
  buf_i32(static_cast<std::int32_t>(initial_response.size()));
  buf_bytes(std::as_bytes(std::span{initial_response}));
  co_await commit_frame_with_tag('p');
}


awaitable<void> wire_channel::write_sasl_response(std::string_view response) {
  frame_buf_.clear();
  buf_bytes(std::as_bytes(std::span{response}));
  co_await commit_frame_with_tag('p');
}


awaitable<void> wire_channel::write_parse(
  std::string_view stmt_name,
  std::string_view sql,
  std::span<const oid_t> param_oids
) {
  frame_buf_.clear();
  buf_cstring(stmt_name);
  buf_cstring(sql);
  buf_i16(static_cast<std::int16_t>(param_oids.size()));
  for (oid_t oid : param_oids) {
    buf_u32(oid);
  }
  co_await commit_frame_with_tag('P');
}


awaitable<void> wire_channel::write_bind(
  std::string_view portal_name,
  std::string_view stmt_name,
  const std::vector<db::value>& params
) {
  frame_buf_.clear();
  buf_cstring(portal_name);
  buf_cstring(stmt_name);

  // Формат-коды параметров: 0 = text (для std::string), 1 = binary (для остальных)
  buf_i16(static_cast<std::int16_t>(params.size()));
  for (const auto& p : params) {
    const bool is_binary = std::visit([](const auto& v) -> bool {
      using T = std::decay_t<decltype(v)>;
      return !std::same_as<T, std::string>;
    }, p);
    buf_i16(is_binary ? 1 : 0);
  }

  // Значения параметров
  buf_i16(static_cast<std::int16_t>(params.size()));
  for (const auto& p : params) {
    std::visit([this](const auto& val) {
      using T = std::decay_t<decltype(val)>;
      if constexpr (std::same_as<T, std::nullptr_t>) {
        buf_i32(-1);
      } else if constexpr (std::same_as<T, bool>) {
        buf_i32(1);
        frame_buf_.push_back(val ? std::byte{1} : std::byte{0});
      } else if constexpr (std::same_as<T, std::int64_t>) {
        buf_i32(8);
        append_be(frame_buf_, val);
      } else if constexpr (std::same_as<T, double>) {
        buf_i32(8);
        append_be(frame_buf_, std::bit_cast<std::uint64_t>(val));
      } else if constexpr (std::same_as<T, std::string>) {
        buf_i32(static_cast<std::int32_t>(val.size()));
        buf_bytes(std::as_bytes(std::span{val}));
      } else if constexpr (std::same_as<T, std::vector<std::byte>>) {
        buf_i32(static_cast<std::int32_t>(val.size()));
        buf_bytes(val);
      } else if constexpr (std::same_as<T, conserv::uuid>) {
        buf_i32(static_cast<std::int32_t>(conserv::uuid::byte_size));
        buf_bytes(val.as_bytes());
      } else if constexpr (std::same_as<T, std::chrono::system_clock::time_point>) {
        using namespace std::chrono;
        const auto unix_us = duration_cast<microseconds>(val.time_since_epoch()).count();
        const auto pg_us = static_cast<std::uint64_t>(unix_us - pg_epoch_offset_us);
        buf_i32(8);
        append_be(frame_buf_, pg_us);
      } else if constexpr (std::same_as<T, std::chrono::year_month_day>) {
        using namespace std::chrono;
        constexpr std::int64_t pg_epoch_days = 10957; // 1970-01-01 -> 2000-01-01
        const auto unix_days = sys_days{val}.time_since_epoch().count();
        const auto pg_days = static_cast<std::int32_t>(unix_days - pg_epoch_days);
        buf_i32(4);
        append_be(frame_buf_, pg_days);
      } else if constexpr (std::same_as<T, std::any>) {
        throw db::value_error("unsupported std::any parameter in PostgreSQL bind");
      }
    }, p);
  }

  // Формат-код колонок результата: 1 код со значением 1 => все колонки в бинарном формате
  buf_i16(1);
  buf_i16(1);

  co_await commit_frame_with_tag('B');
}


awaitable<void> wire_channel::write_describe(char target_type, std::string_view name) {
  frame_buf_.clear();
  frame_buf_.push_back(static_cast<std::byte>(target_type));
  buf_cstring(name);
  co_await commit_frame_with_tag('D');
}


awaitable<void> wire_channel::write_execute(std::string_view portal_name, std::int32_t max_rows) {
  frame_buf_.clear();
  buf_cstring(portal_name);
  buf_i32(max_rows);
  co_await commit_frame_with_tag('E');
}


awaitable<void> wire_channel::write_flush() {
  frame_buf_.clear();
  co_await commit_frame_with_tag('H');
}


awaitable<void> wire_channel::write_close(char target_type, std::string_view name) {
  frame_buf_.clear();
  frame_buf_.push_back(static_cast<std::byte>(target_type));
  buf_cstring(name);
  co_await commit_frame_with_tag('C');
}


awaitable<void> wire_channel::write_sync() {
  frame_buf_.clear();
  co_await commit_frame_with_tag('S');
}


awaitable<void> wire_channel::write_terminate() {
  frame_buf_.clear();
  co_await commit_frame_with_tag('X');
}


void wire_channel::buf_i16(std::int16_t v) {
  append_be(frame_buf_, v);
}


void wire_channel::buf_i32(std::int32_t v) {
  append_be(frame_buf_, v);
}


void wire_channel::buf_u32(std::uint32_t u) {
  buf_i32(static_cast<std::int32_t>(u));
}


void wire_channel::buf_cstring(std::string_view s) {
  buf_bytes(std::as_bytes(std::span{s}));
  frame_buf_.push_back(std::byte{0});
}


void wire_channel::buf_bytes(std::span<const std::byte> data) {
  frame_buf_.insert(frame_buf_.end(), data.begin(), data.end());
}


awaitable<void> wire_channel::commit_frame_with_tag(char tag) {
  const auto body_len = static_cast<std::uint32_t>(4 + frame_buf_.size());
  std::array<std::byte, 5> header{
    static_cast<std::byte>(tag),
    static_cast<std::byte>((body_len >> 24) & 0xFFu),
    static_cast<std::byte>((body_len >> 16) & 0xFFu),
    static_cast<std::byte>((body_len >> 8) & 0xFFu),
    static_cast<std::byte>(body_len & 0xFFu)
  };

  co_await writer_.write_all(header);
  if (!frame_buf_.empty()) {
    co_await writer_.write_all(frame_buf_);
    frame_buf_.clear();
  }
}


std::vector<oid_t> infer_param_oids(const std::vector<db::value>& params) {
  std::vector<oid_t> oids;
  oids.reserve(params.size());
  for (const auto& p : params) {
    const oid_t oid = std::visit([](const auto& val) -> oid_t {
      using T = std::decay_t<decltype(val)>;
      if constexpr (std::same_as<T, std::nullptr_t>) {
        return pg_oid::unspecified;
      } else if constexpr (std::same_as<T, bool>) {
        return pg_oid::bool_type;
      } else if constexpr (std::same_as<T, std::int64_t>) {
        return pg_oid::int8;
      } else if constexpr (std::same_as<T, double>) {
        return pg_oid::float8;
      } else if constexpr (std::same_as<T, std::string>) {
        return pg_oid::text;
      } else if constexpr (std::same_as<T, std::vector<std::byte>>) {
        return pg_oid::bytea;
      } else if constexpr (std::same_as<T, conserv::uuid>) {
        return pg_oid::uuid;
      } else if constexpr (std::same_as<T, std::chrono::system_clock::time_point>) {
        return pg_oid::timestamptz;
      } else if constexpr (std::same_as<T, std::chrono::year_month_day>) {
        return pg_oid::date;
      } else if constexpr (std::same_as<T, std::any>) {
        throw db::value_error("unsupported std::any parameter in PostgreSQL query");
      }
    }, p);
    oids.push_back(oid);
  }
  return oids;
}


std::string format_literal_element(const db::value& raw) {
  return std::visit([](const auto& val) -> std::string {
    using V = std::decay_t<decltype(val)>;
    if constexpr (std::same_as<V, std::nullptr_t>) {
      return "NULL";
    } else if constexpr (std::same_as<V, bool>) {
      return val ? "t" : "f";
    } else if constexpr (std::same_as<V, std::int64_t>) {
      return std::to_string(val);
    } else if constexpr (std::same_as<V, double>) {
      return std::format("{}", val);
    } else if constexpr (std::same_as<V, conserv::uuid>) {
      return val.to_string();
    } else if constexpr (std::same_as<V, std::chrono::year_month_day>) {
      return std::format("{:%F}", val);
    } else if constexpr (std::same_as<V, std::chrono::system_clock::time_point>) {
      using namespace std::chrono;
      const auto us = duration_cast<microseconds>(val.time_since_epoch()).count();
      const auto secs = floor<seconds>(val);
      const auto rem_us = us - duration_cast<microseconds>(secs.time_since_epoch()).count();
      return std::format(
        "\"{:%Y-%m-%d %H:%M:%S}.{:06}+00\"",
        secs,
        rem_us < 0 ? -rem_us : rem_us
      );
    } else if constexpr (std::same_as<V, std::string>) {
      std::string out = "\"";
      for (char c : val) {
        if (c == '"' || c == '\\') {
          out.push_back('\\');
        }
        out.push_back(c);
      }
      out.push_back('"');
      return out;
    } else if constexpr (std::same_as<V, std::vector<std::byte>>) {
      return std::format("\"\\\\x{}\"", conserv::codec::hex::encode(val));
    } else if constexpr (std::same_as<V, std::any>) {
      throw db::value_error("nested std::any inside PostgreSQL literal is not supported");
    }
  }, raw);
}


std::vector<column_meta> parse_row_description(std::span<const std::byte> payload) {
  if (payload.size() < 2) {
    throw db::database_error("malformed RowDescription message");
  }
  const std::int16_t field_count = read_be<std::int16_t>(payload.data());
  auto cursor = payload.subspan(2);

  std::vector<column_meta> cols;
  cols.reserve(static_cast<std::size_t>(field_count));

  for (std::int16_t i = 0; i < field_count; ++i) {
    const std::string_view name = read_cstring(cursor);
    if (cursor.size() < 18) {
      throw db::database_error("truncated field descriptor in RowDescription");
    }
    const oid_t type_oid = read_be<std::uint32_t>(cursor.data() + 6);
    const std::int16_t format_code = read_be<std::int16_t>(cursor.data() + 16);
    cursor = cursor.subspan(18);

    cols.push_back(column_meta{
      .name = std::string(name),
      .type_oid = type_oid,
      .format_code = format_code,
    });
  }

  return cols;
}


db::row parse_data_row(
  std::span<const std::byte> payload,
  std::span<const column_meta> columns,
  const db::row::column_names_ptr& column_names
) {
  if (payload.size() < 2) {
    throw db::database_error("malformed DataRow message");
  }
  const std::int16_t col_count = read_be<std::int16_t>(payload.data());
  auto cursor = payload.subspan(2);

  std::vector<db::value> values;
  values.reserve(static_cast<std::size_t>(col_count));

  for (std::int16_t i = 0; i < col_count; ++i) {
    if (cursor.size() < 4) {
      throw db::database_error("truncated column length in DataRow");
    }
    const std::int32_t len = read_be<std::int32_t>(cursor.data());
    cursor = cursor.subspan(4);

    if (len < 0) {
      values.emplace_back(nullptr);
      continue;
    }

    const auto ulen = static_cast<std::size_t>(len);
    if (cursor.size() < ulen) {
      throw db::database_error("truncated column data in DataRow");
    }

    const auto field_bytes = cursor.subspan(0, ulen);
    cursor = cursor.subspan(ulen);

    if (static_cast<std::size_t>(i) < columns.size()) {
      values.push_back(decode_field(field_bytes, columns[static_cast<std::size_t>(i)]));
    } else {
      values.emplace_back(std::string(reinterpret_cast<const char*>(field_bytes.data()), ulen));
    }
  }

  return db::row(column_names, std::move(values));
}


std::uint64_t parse_command_complete(std::span<const std::byte> payload) {
  auto cursor = payload;
  const std::string_view tag = read_cstring(cursor);

  const auto last_space = tag.rfind(' ');
  if (last_space == std::string_view::npos) {
    return 0;
  }

  const std::string_view num_str = tag.substr(last_space + 1);
  std::uint64_t affected = 0;
  auto [ptr, ec] = std::from_chars(num_str.data(), num_str.data() + num_str.size(), affected);
  if (ec == std::errc{} && ptr == num_str.data() + num_str.size()) {
    return affected;
  }
  return 0;
}


[[noreturn]] void throw_pg_error_response(std::span<const std::byte> payload) {
  auto cursor = payload;
  std::string_view severity;
  std::string_view code;
  std::string_view message;
  std::string_view detail;

  while (!cursor.empty()) {
    const char field_type = static_cast<char>(cursor[0]);
    cursor = cursor.subspan(1);
    if (field_type == '\0') {
      break;
    }
    const std::string_view val = read_cstring(cursor);
    switch (field_type) {
    case 'S':
    case 'V':
      severity = val;
      break;
    case 'C':
      code = val;
      break;
    case 'M':
      message = val;
      break;
    case 'D':
      detail = val;
      break;
    default:
      break;
    }
  }

  std::string full_msg = std::format(
    "PostgreSQL {} ({}): {}",
    severity.empty() ? "ERROR" : severity,
    code.empty() ? "XX000" : code,
    message.empty() ? "unknown error" : message
  );
  if (!detail.empty()) {
    std::format_to(std::back_inserter(full_msg), " — {}", detail);
  }

  if (code.starts_with("23")) {
    throw db::constraint_error(full_msg);
  }

  throw db::database_error(full_msg);
}


} // namespace conserv::db::pg::detail
