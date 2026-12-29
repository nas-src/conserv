module conserv.codec;

import std;
import conserv;
import :base64;


namespace conserv::codec::base64 {
namespace {


constexpr char k_std_alphabet[] =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr char k_url_alphabet[] =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";


std::string encode_impl(std::span<const std::byte> data, const char* alphabet, bool pad) {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(data.data());
  const std::size_t len = data.size();

  std::string out;
  out.reserve(((len + 2) / 3) * 4);

  std::size_t i = 0;
  while (i + 3 <= len) {
    const std::uint32_t triple = (static_cast<std::uint32_t>(bytes[i + 0]) << 16) |
                                 (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
                                 static_cast<std::uint32_t>(bytes[i + 2]);
    out.push_back(alphabet[(triple >> 18) & 0x3Fu]);
    out.push_back(alphabet[(triple >> 12) & 0x3Fu]);
    out.push_back(alphabet[(triple >> 6) & 0x3Fu]);
    out.push_back(alphabet[triple & 0x3Fu]);
    i += 3;
  }

  const std::size_t rem = len - i;
  if (rem == 1) {
    const std::uint32_t triple = static_cast<std::uint32_t>(bytes[i]) << 16;
    out.push_back(alphabet[(triple >> 18) & 0x3Fu]);
    out.push_back(alphabet[(triple >> 12) & 0x3Fu]);
    if (pad) {
      out.push_back('=');
      out.push_back('=');
    }
  } else if (rem == 2) {
    const std::uint32_t triple = (static_cast<std::uint32_t>(bytes[i + 0]) << 16) |
                                 (static_cast<std::uint32_t>(bytes[i + 1]) << 8);
    out.push_back(alphabet[(triple >> 18) & 0x3Fu]);
    out.push_back(alphabet[(triple >> 12) & 0x3Fu]);
    out.push_back(alphabet[(triple >> 6) & 0x3Fu]);
    if (pad) {
      out.push_back('=');
    }
  }

  return out;
}


constexpr int decode_std_char(char c) noexcept {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
  if (c >= '0' && c <= '9') return 52 + (c - '0');
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}


constexpr int decode_url_char(char c) noexcept {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
  if (c >= '0' && c <= '9') return 52 + (c - '0');
  if (c == '-') return 62;
  if (c == '_') return 63;
  return -1;
}


std::optional<std::vector<std::byte>> decode_impl(std::string_view encoded, bool url_safe) noexcept {
  if (encoded.empty()) {
    return std::vector<std::byte>{};
  }

  std::size_t pad_count = 0;
  if (encoded.back() == '=') {
    ++pad_count;
    if (encoded.size() >= 2 && encoded[encoded.size() - 2] == '=') {
      ++pad_count;
    }
  }

  if (!url_safe) {
    if (encoded.size() % 4 != 0) {
      return std::nullopt;
    }
  } else {
    if (pad_count > 0 && encoded.size() % 4 != 0) {
      return std::nullopt;
    }
    const std::size_t unpadded_rem = (encoded.size() - pad_count) % 4;
    if (unpadded_rem == 1) {
      return std::nullopt;
    }
  }

  const std::string_view body = encoded.substr(0, encoded.size() - pad_count);
  if (body.find('=') != std::string_view::npos) {
    return std::nullopt;
  }

  const auto decode_fn = url_safe ? decode_url_char : decode_std_char;
  const std::size_t full_quads = body.size() / 4;
  const std::size_t rem = body.size() % 4;

  std::vector<std::byte> out;
  out.reserve(full_quads * 3 + (rem > 0 ? rem - 1 : 0));

  for (std::size_t q = 0; q < full_quads; ++q) {
    const std::size_t idx = q * 4;
    const int c0 = decode_fn(body[idx + 0]);
    const int c1 = decode_fn(body[idx + 1]);
    const int c2 = decode_fn(body[idx + 2]);
    const int c3 = decode_fn(body[idx + 3]);
    if (c0 < 0 || c1 < 0 || c2 < 0 || c3 < 0) {
      return std::nullopt;
    }

    const std::uint32_t triple = (static_cast<std::uint32_t>(c0) << 18) |
                                 (static_cast<std::uint32_t>(c1) << 12) |
                                 (static_cast<std::uint32_t>(c2) << 6) |
                                 static_cast<std::uint32_t>(c3);

    out.push_back(static_cast<std::byte>((triple >> 16) & 0xFFu));
    out.push_back(static_cast<std::byte>((triple >> 8) & 0xFFu));
    out.push_back(static_cast<std::byte>(triple & 0xFFu));
  }

  if (rem == 2) {
    const std::size_t idx = full_quads * 4;
    const int c0 = decode_fn(body[idx + 0]);
    const int c1 = decode_fn(body[idx + 1]);
    if (c0 < 0 || c1 < 0) {
      return std::nullopt;
    }
    const std::uint32_t triple = (static_cast<std::uint32_t>(c0) << 18) |
                                 (static_cast<std::uint32_t>(c1) << 12);
    out.push_back(static_cast<std::byte>((triple >> 16) & 0xFFu));
  } else if (rem == 3) {
    const std::size_t idx = full_quads * 4;
    const int c0 = decode_fn(body[idx + 0]);
    const int c1 = decode_fn(body[idx + 1]);
    const int c2 = decode_fn(body[idx + 2]);
    if (c0 < 0 || c1 < 0 || c2 < 0) {
      return std::nullopt;
    }
    const std::uint32_t triple = (static_cast<std::uint32_t>(c0) << 18) |
                                 (static_cast<std::uint32_t>(c1) << 12) |
                                 (static_cast<std::uint32_t>(c2) << 6);
    out.push_back(static_cast<std::byte>((triple >> 16) & 0xFFu));
    out.push_back(static_cast<std::byte>((triple >> 8) & 0xFFu));
  }

  return out;
}


} // namespace


std::string encode(std::span<const std::byte> data) {
  return encode_impl(data, k_std_alphabet, true);
}


std::optional<std::vector<std::byte>> decode(std::string_view encoded) noexcept {
  return decode_impl(encoded, false);
}


std::string encode_url(std::span<const std::byte> data, bool pad) {
  return encode_impl(data, k_url_alphabet, pad);
}


std::optional<std::vector<std::byte>> decode_url(std::string_view encoded) noexcept {
  return decode_impl(encoded, true);
}


encoder::encoder(bool url_safe, bool pad) noexcept
  : url_safe_(url_safe)
  , pad_(pad) {
}


std::string encoder::update(std::span<const std::byte> data) {
  if (data.empty()) {
    return {};
  }

  const char* alphabet = url_safe_ ? k_url_alphabet : k_std_alphabet;
  std::string out;
  out.reserve(((tail_len_ + data.size()) / 3) * 4);

  if (tail_len_ > 0) {
    const std::size_t need = 3 - tail_len_;
    if (data.size() < need) {
      std::memcpy(tail_.data() + tail_len_, data.data(), data.size());
      tail_len_ += data.size();
      return out;
    }

    std::array<std::byte, 3> block{};
    std::memcpy(block.data(), tail_.data(), tail_len_);
    std::memcpy(block.data() + tail_len_, data.data(), need);
    out.append(encode_impl(block, alphabet, false));

    data = data.subspan(need);
    tail_len_ = 0;
  }

  const std::size_t full_bytes = (data.size() / 3) * 3;
  if (full_bytes > 0) {
    out.append(encode_impl(data.subspan(0, full_bytes), alphabet, false));
  }

  const std::size_t rem = data.size() - full_bytes;
  if (rem > 0) {
    std::memcpy(tail_.data(), data.data() + full_bytes, rem);
    tail_len_ = rem;
  }

  return out;
}


std::string encoder::update(std::span<const std::uint8_t> data) {
  return update(std::as_bytes(data));
}


std::string encoder::update(std::string_view text) {
  return update(std::as_bytes(std::span{text}));
}


std::string encoder::finalize() {
  if (tail_len_ == 0) {
    return {};
  }
  const char* alphabet = url_safe_ ? k_url_alphabet : k_std_alphabet;
  const std::size_t len = tail_len_;
  tail_len_ = 0;
  return encode_impl(std::span<const std::byte>{tail_.data(), len}, alphabet, pad_);
}


void encoder::reset() noexcept {
  tail_len_ = 0;
}


std::vector<std::byte> decoder::update(std::string_view encoded) {
  if (encoded.empty()) {
    return {};
  }
  if (seen_padding_) {
    throw invalid_argument("unexpected data after Base64 padding '='");
  }

  std::vector<std::byte> out;
  out.reserve(((tail_len_ + encoded.size()) / 4) * 3);

  auto process_quad = [&](std::string_view quad) {
    if (quad.find('=') != std::string_view::npos) {
      seen_padding_ = true;
    }
    auto decoded = decode_impl(quad, url_safe_);
    if (!decoded.has_value()) {
      throw invalid_argument("invalid Base64 chunk in stream");
    }
    out.insert(out.end(), decoded->begin(), decoded->end());
  };

  if (tail_len_ > 0) {
    const std::size_t need = 4 - tail_len_;
    if (encoded.size() < need) {
      std::memcpy(tail_.data() + tail_len_, encoded.data(), encoded.size());
      tail_len_ += encoded.size();
      return out;
    }

    std::array<char, 4> quad{};
    std::memcpy(quad.data(), tail_.data(), tail_len_);
    std::memcpy(quad.data() + tail_len_, encoded.data(), need);
    process_quad(std::string_view{quad.data(), 4});

    encoded.remove_prefix(need);
    tail_len_ = 0;
  }

  const std::size_t full_chars = (encoded.size() / 4) * 4;
  if (full_chars > 0) {
    process_quad(encoded.substr(0, full_chars));
  }

  const std::size_t rem = encoded.size() - full_chars;
  if (rem > 0) {
    std::memcpy(tail_.data(), encoded.data() + full_chars, rem);
    tail_len_ = rem;
  }

  return out;
}


std::vector<std::byte> decoder::finalize() {
  if (tail_len_ == 0) {
    reset();
    return {};
  }
  if (!url_safe_ || seen_padding_) {
    reset();
    throw invalid_argument("incomplete Base64 block at end of stream");
  }

  const std::size_t len = tail_len_;
  reset();

  auto decoded = decode_impl(std::string_view{tail_.data(), len}, true);
  if (!decoded.has_value()) {
    throw invalid_argument("invalid trailing Base64URL characters");
  }
  return std::move(*decoded);
}


} // namespace conserv::codec::base64
