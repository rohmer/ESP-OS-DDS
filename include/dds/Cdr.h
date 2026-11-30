#pragma once
#include "Types.h"

namespace dds {
enum class Endianness : std::uint8_t { Little, Big };
// Bounded CDR1 primitives at origin zero, without an encapsulation header.
// No allocation. Failure is sticky and retains the primitive/composite cursor.
class CdrWriter {
    MutableBytes output_;
    std::size_t position_{0};
    Endianness endian_;
    Result result_{};
    bool integer(std::uint64_t value, std::size_t width) noexcept;
public:
    explicit CdrWriter(MutableBytes output, Endianness endian = Endianness::Little) noexcept : output_(output), endian_(endian) {}
    [[nodiscard]] bool u8(std::uint8_t value) noexcept;
    [[nodiscard]] bool u16(std::uint16_t value) noexcept;
    [[nodiscard]] bool u32(std::uint32_t value) noexcept;
    [[nodiscard]] bool u64(std::uint64_t value) noexcept;
    [[nodiscard]] bool i8(std::int8_t value) noexcept;
    [[nodiscard]] bool i16(std::int16_t value) noexcept;
    [[nodiscard]] bool i32(std::int32_t value) noexcept;
    [[nodiscard]] bool i64(std::int64_t value) noexcept;
    [[nodiscard]] bool boolean(bool value) noexcept;
    [[nodiscard]] bool f32(float value) noexcept;
    [[nodiscard]] bool f64(double value) noexcept;
    [[nodiscard]] bool string(std::string_view value) noexcept;
    [[nodiscard]] bool octets(Bytes value) noexcept;
    [[nodiscard]] bool sequence(Bytes value) noexcept;
    [[nodiscard]] Bytes written() const noexcept { return output_.first(position_); }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    [[nodiscard]] Result result() const noexcept { return result_; }
};
class CdrReader {
    Bytes input_;
    std::size_t position_{0};
    Endianness endian_;
    Result result_{};
    bool integer(std::uint64_t& value, std::size_t width) noexcept;
public:
    explicit CdrReader(Bytes input, Endianness endian = Endianness::Little) noexcept : input_(input), endian_(endian) {}
    [[nodiscard]] bool u8(std::uint8_t& value) noexcept;
    [[nodiscard]] bool u16(std::uint16_t& value) noexcept;
    [[nodiscard]] bool u32(std::uint32_t& value) noexcept;
    [[nodiscard]] bool u64(std::uint64_t& value) noexcept;
    [[nodiscard]] bool i8(std::int8_t& value) noexcept;
    [[nodiscard]] bool i16(std::int16_t& value) noexcept;
    [[nodiscard]] bool i32(std::int32_t& value) noexcept;
    [[nodiscard]] bool i64(std::int64_t& value) noexcept;
    [[nodiscard]] bool boolean(bool& value) noexcept;
    [[nodiscard]] bool f32(float& value) noexcept;
    [[nodiscard]] bool f64(double& value) noexcept;
    [[nodiscard]] bool string(std::string_view& value, std::size_t maxBytes = 65535) noexcept;
    [[nodiscard]] bool octets(std::size_t count, Bytes& value) noexcept;
    [[nodiscard]] bool sequence(Bytes& value, std::size_t maxBytes = 65535) noexcept;
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    [[nodiscard]] std::size_t remaining() const noexcept { return input_.size() - position_; }
    [[nodiscard]] Result result() const noexcept { return result_; }
    [[nodiscard]] Result finish() const noexcept;
};
} // namespace dds
