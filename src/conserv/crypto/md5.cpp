module conserv.crypto;

import std;
import :md5;


namespace conserv::crypto::md5 {
namespace {


constexpr std::array<std::uint32_t, 64> k_shifts = {
  7, 12, 17, 22,  7, 12, 17, 22,  7, 12, 17, 22,  7, 12, 17, 22,
  5,  9, 14, 20,  5,  9, 14, 20,  5,  9, 14, 20,  5,  9, 14, 20,
  4, 11, 16, 23,  4, 11, 16, 23,  4, 11, 16, 23,  4, 11, 16, 23,
  6, 10, 15, 21,  6, 10, 15, 21,  6, 10, 15, 21,  6, 10, 15, 21
};

constexpr std::array<std::uint32_t, 64> k_sine_constants = {
  0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
  0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
  0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
  0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
  0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
  0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
  0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
  0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
  0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
  0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
  0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
  0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
  0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
  0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
  0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
  0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
};

constexpr std::array<std::uint32_t, 4> k_initial_state = {
  0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u
};


} // namespace


hasher::hasher() noexcept {
  reset();
}


void hasher::reset() noexcept {
  state_ = k_initial_state;
  buffer_len_ = 0;
  total_bytes_ = 0;
}


void hasher::update(std::span<const std::byte> data) noexcept {
  if (data.empty()) {
    return;
  }

  const auto* ptr = reinterpret_cast<const std::uint8_t*>(data.data());
  std::size_t remaining = data.size();
  total_bytes_ += remaining;

  if (buffer_len_ > 0) {
    const std::size_t space = block_size - buffer_len_;
    const std::size_t to_copy = std::min(space, remaining);
    std::memcpy(buffer_.data() + buffer_len_, ptr, to_copy);
    buffer_len_ += to_copy;
    ptr += to_copy;
    remaining -= to_copy;

    if (buffer_len_ == block_size) {
      process_block(buffer_.data());
      buffer_len_ = 0;
    }
  }

  while (remaining >= block_size) {
    process_block(ptr);
    ptr += block_size;
    remaining -= block_size;
  }

  if (remaining > 0) {
    std::memcpy(buffer_.data(), ptr, remaining);
    buffer_len_ = remaining;
  }
}


digest hasher::finalize() const noexcept {
  hasher copy = *this;
  const std::uint64_t total_bits = copy.total_bytes_ * 8;

  const std::byte pad_one{0x80};
  copy.update(std::span{&pad_one, 1});

  const std::byte zero{0x00};
  while (copy.buffer_len_ != 56) {
    copy.update(std::span{&zero, 1});
  }

  // В отличие от SHA-256, длина сообщения в MD5 записывается в little-endian
  std::array<std::byte, 8> len_le{};
  for (int i = 0; i < 8; ++i) {
    len_le[static_cast<std::size_t>(i)] =
      static_cast<std::byte>((total_bits >> (i * 8)) & 0xFFu);
  }
  copy.update(len_le);

  digest result{};
  for (std::size_t i = 0; i < 4; ++i) {
    result[i * 4 + 0] = static_cast<std::uint8_t>(copy.state_[i] & 0xFFu);
    result[i * 4 + 1] = static_cast<std::uint8_t>((copy.state_[i] >> 8) & 0xFFu);
    result[i * 4 + 2] = static_cast<std::uint8_t>((copy.state_[i] >> 16) & 0xFFu);
    result[i * 4 + 3] = static_cast<std::uint8_t>((copy.state_[i] >> 24) & 0xFFu);
  }
  return result;
}


void hasher::process_block(const std::uint8_t* block) noexcept {
  std::array<std::uint32_t, 16> m{};
  for (std::size_t i = 0; i < 16; ++i) {
    const std::size_t idx = i * 4;
    m[i] = static_cast<std::uint32_t>(block[idx + 0]) |
           (static_cast<std::uint32_t>(block[idx + 1]) << 8) |
           (static_cast<std::uint32_t>(block[idx + 2]) << 16) |
           (static_cast<std::uint32_t>(block[idx + 3]) << 24);
  }

  std::uint32_t a = state_[0];
  std::uint32_t b = state_[1];
  std::uint32_t c = state_[2];
  std::uint32_t d = state_[3];

  for (std::size_t i = 0; i < 64; ++i) {
    std::uint32_t f = 0;
    std::size_t g = 0;

    if (i < 16) {
      f = (b & c) | ((~b) & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | ((~d) & c);
      g = (5 * i + 1) % 16;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    } else {
      f = c ^ (b | (~d));
      g = (7 * i) % 16;
    }

    const std::uint32_t temp = d;
    d = c;
    c = b;
    b = b + std::rotl(a + f + k_sine_constants[i] + m[g], static_cast<int>(k_shifts[i]));
    a = temp;
  }

  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
}


digest compute(std::span<const std::byte> data) noexcept {
  hasher h;
  h.update(data);
  return h.finalize();
}


} // namespace conserv::crypto::md5
