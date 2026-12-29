module;

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
  #include <cstdlib>
#elif defined(__linux__)
  #include <sys/random.h>
  #include <cerrno>
#elif defined(_WIN32)
  #include <windows.h>
  #include <bcrypt.h>
#endif

module conserv;

import std;
import :uuid;


namespace conserv {
namespace {


void fill_entropy(std::span<std::uint8_t> out) {
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
  ::arc4random_buf(out.data(), out.size());
#elif defined(__linux__)
  std::size_t offset = 0;
  while (offset < out.size()) {
    const ssize_t n = ::getrandom(out.data() + offset, out.size() - offset, 0);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      throw system_error(errno, "getrandom() failed");
    }
    offset += static_cast<std::size_t>(n);
  }
#elif defined(_WIN32)
  const NTSTATUS status = ::BCryptGenRandom(
    nullptr,
    out.data(),
    static_cast<ULONG>(out.size()),
    BCRYPT_USE_SYSTEM_PREFERRED_RNG
  );
  if (status < 0) {
    throw runtime_error("BCryptGenRandom() failed");
  }
#else
  std::random_device rd;
  std::size_t i = 0;
  while (i < out.size()) {
    const unsigned int val = rd();
    const std::size_t chunk = std::min(sizeof(val), out.size() - i);
    std::memcpy(out.data() + i, &val, chunk);
    i += chunk;
  }
#endif
}


struct v7_monotonic_state {
  std::mutex    mutex;
  std::uint64_t last_ts  = 0;
  std::uint16_t last_seq = 0;
};


v7_monotonic_state& global_v7_state() noexcept {
  static v7_monotonic_state state;
  return state;
}


constexpr int hex_digit(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}


} // namespace


uuid uuid::nil() noexcept {
  return uuid{};
}


uuid uuid::max() noexcept {
  bytes_type b{};
  b.fill(0xFFu);
  return uuid{b};
}


uuid uuid::v4() {
  bytes_type b{};
  fill_entropy(b);

  // RFC 9562 §5.4: версия 4 (0100xxxx в 7-м байте) и вариант RFC (10xxxxxx в 9-м байте)
  b[6] = static_cast<std::uint8_t>((b[6] & 0x0Fu) | 0x40u);
  b[8] = static_cast<std::uint8_t>((b[8] & 0x3Fu) | 0x80u);

  return uuid{b};
}


uuid uuid::v7() {
  using namespace std::chrono;

  const auto now_ms = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
  const auto raw_ts = static_cast<std::uint64_t>(now_ms);

  bytes_type b{};
  // Заполняем случайные байты заранее (вне блокировки мьютекса)
  fill_entropy(std::span<std::uint8_t>{b}.subspan(6));

  const auto random_seed_seq = static_cast<std::uint16_t>(
    ((static_cast<std::uint32_t>(b[6]) << 8) | static_cast<std::uint32_t>(b[7])) & 0x07FFu
  );

  std::uint64_t ts = raw_ts;
  std::uint16_t seq = 0;

  {
    auto& state = global_v7_state();
    std::lock_guard lock(state.mutex);

    if (ts > state.last_ts) {
      state.last_ts = ts;
      state.last_seq = random_seed_seq;
    } else {
      // Часы не сдвинулись вперёд (та же миллисекунда или небольшой откат NTP)
      ts = state.last_ts;
      if (state.last_seq < 0x0FFFu) {
        ++state.last_seq;
      } else {
        // Переполнение 12-битного счётчика внутри одной миллисекунды — сдвигаем виртуальную мс
        ++state.last_ts;
        ts = state.last_ts;
        state.last_seq = random_seed_seq;
      }
    }
    seq = state.last_seq;
  }

  // Старшие 48 бит — Unix timestamp в миллисекундах (big-endian)
  b[0] = static_cast<std::uint8_t>((ts >> 40) & 0xFFu);
  b[1] = static_cast<std::uint8_t>((ts >> 32) & 0xFFu);
  b[2] = static_cast<std::uint8_t>((ts >> 24) & 0xFFu);
  b[3] = static_cast<std::uint8_t>((ts >> 16) & 0xFFu);
  b[4] = static_cast<std::uint8_t>((ts >> 8) & 0xFFu);
  b[5] = static_cast<std::uint8_t>(ts & 0xFFu);

  // RFC 9562 §5.7: версия 7 (0111xxxx в 7-м байте) + старшие 4 бита счётчика seq
  b[6] = static_cast<std::uint8_t>(0x70u | ((seq >> 8) & 0x0Fu));
  // Младшие 8 бит счётчика seq
  b[7] = static_cast<std::uint8_t>(seq & 0xFFu);
  // Вариант RFC (10xxxxxx в 9-м байте)
  b[8] = static_cast<std::uint8_t>((b[8] & 0x3Fu) | 0x80u);

  return uuid{b};
}


std::optional<uuid> uuid::parse(std::string_view str) noexcept {
  if (str.size() == 38 && str.front() == '{' && str.back() == '}') {
    str.remove_prefix(1);
    str.remove_suffix(1);
  }

  const bool has_hyphens = (str.size() == 36);
  if (!has_hyphens && str.size() != 32) {
    return std::nullopt;
  }

  bytes_type out{};
  std::size_t pos = 0;

  for (std::size_t i = 0; i < byte_size; ++i) {
    if (has_hyphens && (i == 4 || i == 6 || i == 8 || i == 10)) {
      if (str[pos] != '-') {
        return std::nullopt;
      }
      ++pos;
    }

    const int hi = hex_digit(str[pos]);
    const int lo = hex_digit(str[pos + 1]);
    if (hi < 0 || lo < 0) {
      return std::nullopt;
    }

    out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    pos += 2;
  }

  return uuid{out};
}


char* uuid::format_to(std::span<char, string_size> out) const noexcept {
  constexpr char hex[] = "0123456789abcdef";
  std::size_t pos = 0;

  for (std::size_t i = 0; i < byte_size; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      out[pos++] = '-';
    }
    const std::uint8_t b = bytes_[i];
    out[pos++] = hex[b >> 4];
    out[pos++] = hex[b & 0x0Fu];
  }

  return out.data() + string_size;
}


std::string uuid::to_string() const {
  std::string res(string_size, '\0');
  format_to(std::span<char, string_size>{res.data(), string_size});
  return res;
}


} // namespace conserv
