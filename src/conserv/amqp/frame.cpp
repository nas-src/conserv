module conserv.amqp;

import std;
import conserv;
import :error;
import :types;
import :frame;


namespace conserv::amqp::detail {


void byte_writer::write_u8(std::uint8_t v) {
  buf_.push_back(static_cast<std::byte>(v));
}


void byte_writer::write_i8(std::int8_t v) {
  write_u8(static_cast<std::uint8_t>(v));
}


void byte_writer::write_u16(std::uint16_t v) {
  write_u8(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
  write_u8(static_cast<std::uint8_t>(v & 0xFFu));
}


void byte_writer::write_i16(std::int16_t v) {
  write_u16(static_cast<std::uint16_t>(v));
}


void byte_writer::write_u32(std::uint32_t v) {
  write_u8(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
  write_u8(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
  write_u8(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
  write_u8(static_cast<std::uint8_t>(v & 0xFFu));
}


void byte_writer::write_i32(std::int32_t v) {
  write_u32(static_cast<std::uint32_t>(v));
}


void byte_writer::write_u64(std::uint64_t v) {
  write_u32(static_cast<std::uint32_t>((v >> 32) & 0xFFFFFFFFull));
  write_u32(static_cast<std::uint32_t>(v & 0xFFFFFFFFull));
}


void byte_writer::write_i64(std::int64_t v) {
  write_u64(static_cast<std::uint64_t>(v));
}


void byte_writer::write_f32(float v) {
  write_u32(std::bit_cast<std::uint32_t>(v));
}


void byte_writer::write_f64(double v) {
  write_u64(std::bit_cast<std::uint64_t>(v));
}


void byte_writer::write_bool(bool v) {
  write_u8(v ? 1u : 0u);
}


void byte_writer::write_shortstr(std::string_view s) {
  if (s.size() > 255) {
    throw invalid_argument("AMQP shortstr length exceeds 255 bytes");
  }
  write_u8(static_cast<std::uint8_t>(s.size()));
  write_bytes(std::as_bytes(std::span{s}));
}


void byte_writer::write_longstr(std::string_view s) {
  if (s.size() > std::numeric_limits<std::uint32_t>::max()) {
    throw invalid_argument("AMQP longstr length exceeds uint32_t max");
  }
  write_u32(static_cast<std::uint32_t>(s.size()));
  write_bytes(std::as_bytes(std::span{s}));
}


void byte_writer::write_bytes(std::span<const std::byte> bytes) {
  buf_.insert(buf_.end(), bytes.begin(), bytes.end());
}


void byte_writer::write_table(const field_table& table) {
  byte_writer inner;
  for (const auto& [k, v] : table) {
    inner.write_shortstr(k);
    inner.write_field_value(v);
  }
  const auto payload = inner.data();
  write_u32(static_cast<std::uint32_t>(payload.size()));
  write_bytes(payload);
}


void byte_writer::write_array(const field_array& arr) {
  byte_writer inner;
  for (const auto& item : arr) {
    inner.write_field_value(item);
  }
  const auto payload = inner.data();
  write_u32(static_cast<std::uint32_t>(payload.size()));
  write_bytes(payload);
}


void byte_writer::write_field_value(const field_value& val) {
  std::visit([&](const auto& v) {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::same_as<T, std::nullptr_t>) {
      write_u8('V');
    } else if constexpr (std::same_as<T, bool>) {
      write_u8('t');
      write_bool(v);
    } else if constexpr (std::same_as<T, std::int8_t>) {
      write_u8('b');
      write_i8(v);
    } else if constexpr (std::same_as<T, std::uint8_t>) {
      write_u8('B');
      write_u8(v);
    } else if constexpr (std::same_as<T, std::int16_t>) {
      write_u8('s');
      write_i16(v);
    } else if constexpr (std::same_as<T, std::uint16_t>) {
      write_u8('u');
      write_u16(v);
    } else if constexpr (std::same_as<T, std::int32_t>) {
      write_u8('I');
      write_i32(v);
    } else if constexpr (std::same_as<T, std::uint32_t>) {
      write_u8('i');
      write_u32(v);
    } else if constexpr (std::same_as<T, std::int64_t>) {
      write_u8('l');
      write_i64(v);
    } else if constexpr (std::same_as<T, float>) {
      write_u8('f');
      write_f32(v);
    } else if constexpr (std::same_as<T, double>) {
      write_u8('d');
      write_f64(v);
    } else if constexpr (std::same_as<T, std::string>) {
      write_u8('S');
      write_longstr(v);
    } else if constexpr (std::same_as<T, field_array>) {
      write_u8('A');
      write_array(v);
    } else if constexpr (std::same_as<T, field_table>) {
      write_u8('F');
      write_table(v);
    } else if constexpr (std::same_as<T, std::chrono::system_clock::time_point>) {
      write_u8('T');
      const auto secs = std::chrono::duration_cast<std::chrono::seconds>(v.time_since_epoch()).count();
      write_u64(static_cast<std::uint64_t>(secs));
    }
  }, val.data);
}


void byte_writer::write_basic_properties(const basic_properties& props) {
  std::uint16_t flags = 0;
  if (props.content_type) {
    flags |= (1u << 15);
  }
  if (props.content_encoding) {
    flags |= (1u << 14);
  }
  if (props.headers) {
    flags |= (1u << 13);
  }
  if (props.mode) {
    flags |= (1u << 12);
  }
  if (props.priority) {
    flags |= (1u << 11);
  }
  if (props.correlation_id) {
    flags |= (1u << 10);
  }
  if (props.reply_to) {
    flags |= (1u << 9);
  }
  if (props.expiration) {
    flags |= (1u << 8);
  }
  if (props.message_id) {
    flags |= (1u << 7);
  }
  if (props.timestamp) {
    flags |= (1u << 6);
  }
  if (props.type) {
    flags |= (1u << 5);
  }
  if (props.user_id) {
    flags |= (1u << 4);
  }
  if (props.app_id) {
    flags |= (1u << 3);
  }

  write_u16(flags);
  if (props.content_type) {
    write_shortstr(*props.content_type);
  }
  if (props.content_encoding) {
    write_shortstr(*props.content_encoding);
  }
  if (props.headers) {
    write_table(*props.headers);
  }
  if (props.mode) {
    write_u8(static_cast<std::uint8_t>(*props.mode));
  }
  if (props.priority) {
    write_u8(*props.priority);
  }
  if (props.correlation_id) {
    write_shortstr(*props.correlation_id);
  }
  if (props.reply_to) {
    write_shortstr(*props.reply_to);
  }
  if (props.expiration) {
    write_shortstr(*props.expiration);
  }
  if (props.message_id) {
    write_shortstr(*props.message_id);
  }
  if (props.timestamp) {
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(
      props.timestamp->time_since_epoch()
    ).count();
    write_u64(static_cast<std::uint64_t>(secs));
  }
  if (props.type) {
    write_shortstr(*props.type);
  }
  if (props.user_id) {
    write_shortstr(*props.user_id);
  }
  if (props.app_id) {
    write_shortstr(*props.app_id);
  }
}


std::span<const std::byte> byte_writer::data() const noexcept {
  return buf_;
}


std::vector<std::byte> byte_writer::take() noexcept {
  return std::move(buf_);
}


void byte_writer::clear() noexcept {
  buf_.clear();
}


byte_reader::byte_reader(std::span<const std::byte> data) noexcept
  : data_(data) {
}


std::size_t byte_reader::remaining() const noexcept {
  return data_.size() - pos_;
}


bool byte_reader::empty() const noexcept {
  return pos_ >= data_.size();
}


std::uint8_t byte_reader::read_u8() {
  if (remaining() < 1) {
    throw amqp_error("unexpected end of AMQP frame while reading uint8");
  }
  return static_cast<std::uint8_t>(data_[pos_++]);
}


std::int8_t byte_reader::read_i8() {
  return static_cast<std::int8_t>(read_u8());
}


std::uint16_t byte_reader::read_u16() {
  if (remaining() < 2) {
    throw amqp_error("unexpected end of AMQP frame while reading uint16");
  }
  const auto b0 = static_cast<std::uint16_t>(data_[pos_++]);
  const auto b1 = static_cast<std::uint16_t>(data_[pos_++]);
  return static_cast<std::uint16_t>((b0 << 8) | b1);
}


std::int16_t byte_reader::read_i16() {
  return static_cast<std::int16_t>(read_u16());
}


std::uint32_t byte_reader::read_u32() {
  if (remaining() < 4) {
    throw amqp_error("unexpected end of AMQP frame while reading uint32");
  }
  const auto b0 = static_cast<std::uint32_t>(data_[pos_++]);
  const auto b1 = static_cast<std::uint32_t>(data_[pos_++]);
  const auto b2 = static_cast<std::uint32_t>(data_[pos_++]);
  const auto b3 = static_cast<std::uint32_t>(data_[pos_++]);
  return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}


std::int32_t byte_reader::read_i32() {
  return static_cast<std::int32_t>(read_u32());
}


std::uint64_t byte_reader::read_u64() {
  const auto hi = static_cast<std::uint64_t>(read_u32());
  const auto lo = static_cast<std::uint64_t>(read_u32());
  return (hi << 32) | lo;
}


std::int64_t byte_reader::read_i64() {
  return static_cast<std::int64_t>(read_u64());
}


float byte_reader::read_f32() {
  return std::bit_cast<float>(read_u32());
}


double byte_reader::read_f64() {
  return std::bit_cast<double>(read_u64());
}


bool byte_reader::read_bool() {
  return read_u8() != 0;
}


std::string byte_reader::read_shortstr() {
  const std::size_t len = read_u8();
  const auto bytes = read_bytes(len);
  return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}


std::string byte_reader::read_longstr() {
  const std::size_t len = read_u32();
  const auto bytes = read_bytes(len);
  return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}


std::span<const std::byte> byte_reader::read_bytes(std::size_t count) {
  if (remaining() < count) {
    throw amqp_error("unexpected end of AMQP frame while reading byte slice");
  }
  auto slice = data_.subspan(pos_, count);
  pos_ += count;
  return slice;
}


field_table byte_reader::read_table() {
  const std::size_t len = read_u32();
  byte_reader sub(read_bytes(len));
  field_table table;
  while (!sub.empty()) {
    std::string key = sub.read_shortstr();
    field_value val = sub.read_field_value();
    table.insert_or_assign(std::move(key), std::move(val));
  }
  return table;
}


field_array byte_reader::read_array() {
  const std::size_t len = read_u32();
  byte_reader sub(read_bytes(len));
  field_array arr;
  while (!sub.empty()) {
    arr.push_back(sub.read_field_value());
  }
  return arr;
}


field_value byte_reader::read_field_value() {
  const char tag = static_cast<char>(read_u8());
  switch (tag) {
  case 'V':
    return field_value{nullptr};
  case 't':
    return field_value{read_bool()};
  case 'b':
    return field_value{read_i8()};
  case 'B':
    return field_value{read_u8()};
  case 's':
    return field_value{read_i16()};
  case 'u':
    return field_value{read_u16()};
  case 'I':
    return field_value{read_i32()};
  case 'i':
    return field_value{read_u32()};
  case 'l':
    return field_value{read_i64()};
  case 'f':
    return field_value{read_f32()};
  case 'd':
    return field_value{read_f64()};
  case 'S':
    return field_value{read_longstr()};
  case 'A':
    return field_value{read_array()};
  case 'F':
    return field_value{read_table()};
  case 'T':
    return field_value{std::chrono::system_clock::time_point{std::chrono::seconds{read_u64()}}};
  default:
    throw amqp_error(std::format("unsupported AMQP field-value tag: '{}'", tag));
  }
}


basic_properties byte_reader::read_basic_properties() {
  std::uint16_t flags = read_u16();
  // Если младший бит выставлен — есть дополнительные слова флагов (пропускаем по спецификации)
  while ((flags & 1u) != 0) {
    (void)read_u16();
  }

  basic_properties props;
  if (flags & (1u << 15)) {
    props.content_type = read_shortstr();
  }
  if (flags & (1u << 14)) {
    props.content_encoding = read_shortstr();
  }
  if (flags & (1u << 13)) {
    props.headers = read_table();
  }
  if (flags & (1u << 12)) {
    props.mode = static_cast<delivery_mode>(read_u8());
  }
  if (flags & (1u << 11)) {
    props.priority = read_u8();
  }
  if (flags & (1u << 10)) {
    props.correlation_id = read_shortstr();
  }
  if (flags & (1u << 9)) {
    props.reply_to = read_shortstr();
  }
  if (flags & (1u << 8)) {
    props.expiration = read_shortstr();
  }
  if (flags & (1u << 7)) {
    props.message_id = read_shortstr();
  }
  if (flags & (1u << 6)) {
    props.timestamp = std::chrono::system_clock::time_point{
      std::chrono::seconds{read_u64()}
    };
  }
  if (flags & (1u << 5)) {
    props.type = read_shortstr();
  }
  if (flags & (1u << 4)) {
    props.user_id = read_shortstr();
  }
  if (flags & (1u << 3)) {
    props.app_id = read_shortstr();
  }
  return props;
}


void encode_frame(
  byte_writer& out,
  frame_type type,
  std::uint16_t channel,
  std::span<const std::byte> payload
) {
  out.write_u8(static_cast<std::uint8_t>(type));
  out.write_u16(channel);
  out.write_u32(static_cast<std::uint32_t>(payload.size()));
  out.write_bytes(payload);
  out.write_u8(static_cast<std::uint8_t>(frame_end_octet));
}


void encode_method_frame(
  byte_writer& out,
  std::uint16_t channel,
  class_id cid,
  std::uint16_t method_id,
  std::span<const std::byte> args
) {
  byte_writer body;
  body.write_u16(static_cast<std::uint16_t>(cid));
  body.write_u16(method_id);
  body.write_bytes(args);
  encode_frame(out, frame_type::method, channel, body.data());
}


} // namespace conserv::amqp::detail
