#include "dds/Cdr.h"
#include <bit>
#include <cstring>
#include <limits>

namespace dds {
namespace {
constexpr std::size_t padding(std::size_t position, std::size_t width) noexcept {
    return (width - position % width) % width;
}
}
bool CdrWriter::integer(std::uint64_t value, std::size_t width) noexcept {
    if (!result_) return false;
    const auto pad = padding(position_, width);
    if (pad > output_.size() - position_ || width > output_.size() - position_ - pad) {
        result_ = Result::failure(Status::ResourceLimit, "CDR output buffer is full"); return false;
    }
    for (std::size_t i = 0; i < pad; ++i) output_[position_++] = 0;
    for (std::size_t i = 0; i < width; ++i) {
        const auto shift = endian_ == Endianness::Little ? i * 8 : (width - 1 - i) * 8;
        output_[position_++] = static_cast<std::uint8_t>(value >> shift);
    }
    return true;
}
bool CdrWriter::u8(std::uint8_t value) noexcept { return integer(value, 1); }
bool CdrWriter::u16(std::uint16_t value) noexcept { return integer(value, 2); }
bool CdrWriter::u32(std::uint32_t value) noexcept { return integer(value, 4); }
bool CdrWriter::u64(std::uint64_t value) noexcept { return integer(value, 8); }
bool CdrWriter::i8(std::int8_t value) noexcept { return u8(std::bit_cast<std::uint8_t>(value)); }
bool CdrWriter::i16(std::int16_t value) noexcept { return u16(std::bit_cast<std::uint16_t>(value)); }
bool CdrWriter::i32(std::int32_t value) noexcept { return u32(std::bit_cast<std::uint32_t>(value)); }
bool CdrWriter::i64(std::int64_t value) noexcept { return u64(std::bit_cast<std::uint64_t>(value)); }
bool CdrWriter::boolean(bool value) noexcept { return u8(value ? 1 : 0); }
bool CdrWriter::f32(float value) noexcept { return u32(std::bit_cast<std::uint32_t>(value)); }
bool CdrWriter::f64(double value) noexcept { return u64(std::bit_cast<std::uint64_t>(value)); }
bool CdrWriter::octets(Bytes value) noexcept {
    if (!result_) return false;
    if (value.size() > output_.size() - position_) {
        result_ = Result::failure(Status::ResourceLimit, "CDR output octets exceed buffer"); return false;
    }
    if (!value.empty()) std::memmove(output_.data() + position_, value.data(), value.size());
    position_ += value.size(); return true;
}
bool CdrWriter::string(std::string_view value) noexcept {
    if (!result_) return false;
    if (value.size() >= std::numeric_limits<std::uint32_t>::max()) {
        result_ = Result::failure(Status::InvalidArgument, "CDR string has excessive length"); return false;
    }
    const auto pad = padding(position_, 4);
    const auto remaining = output_.size() - position_;
    if (pad > remaining || remaining - pad < 5 || value.size() > remaining - pad - 5) {
        result_ = Result::failure(Status::ResourceLimit, "CDR output string exceeds buffer"); return false;
    }
    if (value.find('\0') != std::string_view::npos) {
        result_ = Result::failure(Status::InvalidArgument, "CDR string has embedded NUL"); return false;
    }
    (void)u32(static_cast<std::uint32_t>(value.size() + 1));
    (void)octets(bytes(value));
    return u8(0);
}
bool CdrWriter::sequence(Bytes value) noexcept {
    if (!result_) return false;
    const auto pad = padding(position_, 4);
    const auto remaining = output_.size() - position_;
    if (value.size() > std::numeric_limits<std::uint32_t>::max() || pad > remaining || remaining - pad < 4 || value.size() > remaining - pad - 4) {
        result_ = Result::failure(Status::ResourceLimit, "CDR octet sequence exceeds buffer"); return false;
    }
    (void)u32(static_cast<std::uint32_t>(value.size()));
    return octets(value);
}
bool CdrReader::integer(std::uint64_t& value, std::size_t width) noexcept {
    if (!result_) return false;
    const auto pad = padding(position_, width);
    if (pad > remaining() || width > remaining() - pad) {
        result_ = Result::failure(Status::Malformed, "truncated CDR integer"); return false;
    }
    auto position = position_ + pad;
    std::uint64_t decoded = 0;
    for (std::size_t i = 0; i < width; ++i) {
        const auto shift = endian_ == Endianness::Little ? i * 8 : (width - 1 - i) * 8;
        decoded |= static_cast<std::uint64_t>(input_[position++]) << shift;
    }
    value = decoded; position_ = position; return true;
}
bool CdrReader::u8(std::uint8_t& value) noexcept { std::uint64_t number; if (!integer(number, 1)) return false; value = static_cast<std::uint8_t>(number); return true; }
bool CdrReader::u16(std::uint16_t& value) noexcept { std::uint64_t number; if (!integer(number, 2)) return false; value = static_cast<std::uint16_t>(number); return true; }
bool CdrReader::u32(std::uint32_t& value) noexcept { std::uint64_t number; if (!integer(number, 4)) return false; value = static_cast<std::uint32_t>(number); return true; }
bool CdrReader::u64(std::uint64_t& value) noexcept { return integer(value, 8); }
bool CdrReader::i8(std::int8_t& value) noexcept { std::uint8_t number; if (!u8(number)) return false; value = std::bit_cast<std::int8_t>(number); return true; }
bool CdrReader::i16(std::int16_t& value) noexcept { std::uint16_t number; if (!u16(number)) return false; value = std::bit_cast<std::int16_t>(number); return true; }
bool CdrReader::i32(std::int32_t& value) noexcept { std::uint32_t number; if (!u32(number)) return false; value = std::bit_cast<std::int32_t>(number); return true; }
bool CdrReader::i64(std::int64_t& value) noexcept { std::uint64_t number; if (!u64(number)) return false; value = std::bit_cast<std::int64_t>(number); return true; }
bool CdrReader::f32(float& value) noexcept { std::uint32_t number; if (!u32(number)) return false; value = std::bit_cast<float>(number); return true; }
bool CdrReader::f64(double& value) noexcept { std::uint64_t number; if (!u64(number)) return false; value = std::bit_cast<double>(number); return true; }
bool CdrReader::boolean(bool& value) noexcept {
    if (!result_) return false;
    if (remaining() < 1 || input_[position_] > 1) {
        result_ = Result::failure(Status::Malformed, "invalid or truncated CDR boolean"); return false;
    }
    value = input_[position_++] != 0; return true;
}
bool CdrReader::octets(std::size_t count, Bytes& value) noexcept {
    if (!result_) return false;
    if (count > remaining()) { result_ = Result::failure(Status::Malformed, "truncated CDR octets"); return false; }
    value = input_.subspan(position_, count); position_ += count; return true;
}
bool CdrReader::string(std::string_view& value, std::size_t maxBytes) noexcept {
    if (!result_) return false;
    CdrReader next = *this;
    std::uint32_t count = 0;
    if (!next.u32(count)) { result_ = next.result_; return false; }
    if (!count || static_cast<std::size_t>(count - 1) > maxBytes || count > next.remaining()) {
        result_ = Result::failure(Status::Malformed, "invalid or truncated CDR string length"); return false;
    }
    const auto raw = next.input_.subspan(next.position_, count);
    const auto candidate = text(raw.first(count - 1));
    if (raw.back() != 0 || candidate.find('\0') != std::string_view::npos) {
        result_ = Result::failure(Status::Malformed, "CDR string is not exactly NUL terminated"); return false;
    }
    next.position_ += count; value = candidate; *this = next; return true;
}
bool CdrReader::sequence(Bytes& value, std::size_t maxBytes) noexcept {
    if (!result_) return false;
    CdrReader next = *this;
    std::uint32_t count = 0;
    if (!next.u32(count)) { result_ = next.result_; return false; }
    if (count > maxBytes || count > next.remaining()) { result_ = Result::failure(Status::Malformed, "invalid CDR octet sequence length"); return false; }
    value = next.input_.subspan(next.position_, count); next.position_ += count; *this = next; return true;
}
Result CdrReader::finish() const noexcept {
    if (!result_) return result_;
    return remaining() == 0 ? Result::success() : Result::failure(Status::Malformed, "trailing CDR bytes");
}
} // namespace dds
