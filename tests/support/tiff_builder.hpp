#pragma once

// Builds small little-endian TIFF/DNG files in memory for tests.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace rawdev::test {

class TiffBuilder {
 public:
  static constexpr std::uint16_t type_byte = 1;
  static constexpr std::uint16_t type_ascii = 2;
  static constexpr std::uint16_t type_short = 3;
  static constexpr std::uint16_t type_long = 4;

  struct Entry {
    std::uint16_t tag;
    std::uint16_t type;
    std::uint32_t count;
    std::vector<std::byte> payload;  // value bytes (inline when <= 4 bytes)
  };

  void add_short(std::uint16_t tag, std::uint16_t value) { entries_.push_back({tag, type_short, 1, le(value, 2)}); }
  void add_long(std::uint16_t tag, std::uint32_t value) { entries_.push_back({tag, type_long, 1, le(value, 4)}); }
  /// Replaces the value of an existing single LONG entry.
  void set_long(std::uint16_t tag, std::uint32_t value) {
    for (auto& e : entries_) {
      if (e.tag == tag) {
        e.payload = le(value, 4);
      }
    }
  }
  void add_longs(std::uint16_t tag, std::span<const std::uint32_t> values) {
    std::vector<std::byte> payload;
    for (const std::uint32_t v : values) {
      const auto bytes = le(v, 4);
      payload.insert(payload.end(), bytes.begin(), bytes.end());
    }
    entries_.push_back({tag, type_long, static_cast<std::uint32_t>(values.size()), payload});
  }
  void add_bytes(std::uint16_t tag, std::span<const std::uint8_t> values) {
    std::vector<std::byte> payload;
    for (const std::uint8_t v : values) {
      payload.push_back(std::byte{v});
    }
    entries_.push_back({tag, type_byte, static_cast<std::uint32_t>(values.size()), payload});
  }
  void add_ascii(std::uint16_t tag, std::string_view text) {
    std::vector<std::byte> payload;
    for (const char c : text) {
      payload.push_back(static_cast<std::byte>(c));
    }
    payload.push_back(std::byte{0});
    entries_.push_back({tag, type_ascii, static_cast<std::uint32_t>(payload.size()), payload});
  }

  /// Image data placed after the IFD; StripOffsets must point at strip_offset().
  void set_strip(std::vector<std::byte> strip) { strip_ = std::move(strip); }

  /// Offset at which the strip will be written (valid once all entries are added).
  [[nodiscard]] std::uint32_t strip_offset() const {
    std::size_t offset = 8 + 2 + (entries_.size() * 12) + 4;
    for (const auto& e : entries_) {
      if (e.payload.size() > 4) {
        offset += e.payload.size() + (e.payload.size() % 2);
      }
    }
    return static_cast<std::uint32_t>(offset);
  }

  /// Serialises a single-IFD TIFF. Entries must be added in ascending tag order.
  [[nodiscard]] std::vector<std::byte> build() const {
    std::vector<std::byte> out{std::byte{'I'}, std::byte{'I'}, std::byte{42}, std::byte{0}};
    append(out, le(8, 4));
    append(out, le(static_cast<std::uint32_t>(entries_.size()), 2));

    std::size_t data_offset = 8 + 2 + (entries_.size() * 12) + 4;
    std::vector<std::byte> data;
    for (const auto& e : entries_) {
      append(out, le(e.tag, 2));
      append(out, le(e.type, 2));
      append(out, le(e.count, 4));
      if (e.payload.size() <= 4) {
        auto inline_value = e.payload;
        inline_value.resize(4, std::byte{0});
        append(out, inline_value);
      } else {
        append(out, le(static_cast<std::uint32_t>(data_offset + data.size()), 4));
        append(data, e.payload);
        if (e.payload.size() % 2 != 0) {
          data.push_back(std::byte{0});
        }
      }
    }
    append(out, le(0, 4));  // no next IFD
    append(out, data);
    append(out, strip_);
    return out;
  }

  /// Little-endian encoding of value in size bytes.
  [[nodiscard]] static std::vector<std::byte> le(std::uint32_t value, std::size_t size) {
    std::vector<std::byte> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
      bytes[i] = static_cast<std::byte>((value >> (8U * i)) & 0xFFU);
    }
    return bytes;
  }

 private:
  static void append(std::vector<std::byte>& out, const std::vector<std::byte>& bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
  }

  std::vector<Entry> entries_;
  std::vector<std::byte> strip_;
};

}  // namespace rawdev::test
