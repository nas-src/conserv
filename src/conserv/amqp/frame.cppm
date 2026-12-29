module conserv.amqp:frame;

import std;
import conserv;
import :error;
import :types;


namespace conserv::amqp::detail {


/// Заголовок инициации протокола AMQP 0-9-1 ("AMQP\x00\x00\x09\x01").
inline constexpr std::array<std::byte, 8> protocol_header = {
  std::byte{'A'}, std::byte{'M'}, std::byte{'Q'}, std::byte{'P'},
  std::byte{0},   std::byte{0},   std::byte{9},   std::byte{1},
};


/// Завершающий маркер каждого фрейма AMQP 0-9-1 (0xCE).
inline constexpr std::byte frame_end_octet = std::byte{0xCE};


/// Типы фреймов AMQP 0-9-1.
enum class frame_type : std::uint8_t {
  method    = 1,
  header    = 2,
  body      = 3,
  heartbeat = 8,
};


/// Идентификаторы классов методов AMQP 0-9-1.
enum class class_id : std::uint16_t {
  connection = 10,
  channel    = 20,
  exchange   = 40,
  queue      = 50,
  basic      = 60,
  confirm    = 85,
};


/// Декодированный фрейм AMQP 0-9-1.
struct raw_frame {
  frame_type               type = frame_type::method;
  std::uint16_t            channel = 0;
  std::vector<std::byte>   payload;
};


/// Бинарный сериализатор в сетевом порядке байт (Big-Endian).
class byte_writer {
public:
  void write_u8(std::uint8_t v);
  void write_i8(std::int8_t v);
  void write_u16(std::uint16_t v);
  void write_i16(std::int16_t v);
  void write_u32(std::uint32_t v);
  void write_i32(std::int32_t v);
  void write_u64(std::uint64_t v);
  void write_i64(std::int64_t v);
  void write_f32(float v);
  void write_f64(double v);
  void write_bool(bool v);

  void write_shortstr(std::string_view s);
  void write_longstr(std::string_view s);
  void write_bytes(std::span<const std::byte> bytes);
  void write_table(const field_table& table);
  void write_array(const field_array& arr);
  void write_field_value(const field_value& val);
  void write_basic_properties(const basic_properties& props);

  std::span<const std::byte> data() const noexcept;
  std::vector<std::byte> take() noexcept;
  void clear() noexcept;

private:
  std::vector<std::byte> buf_;
};


/// Бинарный десериализатор из буфера в сетевом порядке байт (Big-Endian).
class byte_reader {
public:
  explicit byte_reader(std::span<const std::byte> data) noexcept;

  std::size_t remaining() const noexcept;
  bool empty() const noexcept;

  std::uint8_t read_u8();
  std::int8_t read_i8();
  std::uint16_t read_u16();
  std::int16_t read_i16();
  std::uint32_t read_u32();
  std::int32_t read_i32();
  std::uint64_t read_u64();
  std::int64_t read_i64();
  float read_f32();
  double read_f64();
  bool read_bool();

  std::string read_shortstr();
  std::string read_longstr();
  std::span<const std::byte> read_bytes(std::size_t count);

  field_table read_table();
  field_array read_array();
  field_value read_field_value();
  basic_properties read_basic_properties();

private:
  std::span<const std::byte> data_;
  std::size_t                pos_ = 0;
};


/// Упаковывает фрейм AMQP (type, channel, size, payload, 0xCE).
void encode_frame(
  byte_writer& out,
  frame_type type,
  std::uint16_t channel,
  std::span<const std::byte> payload
);


/// Упаковывает метод AMQP (class_id + method_id + аргументы) в frame_type::method.
void encode_method_frame(
  byte_writer& out,
  std::uint16_t channel,
  class_id cid,
  std::uint16_t method_id,
  std::span<const std::byte> args = {}
);


} // namespace conserv::amqp::detail
