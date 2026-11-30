#include <dds/Cdr.h>
#include <ucdr/microcdr.h>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
unsigned checks = 0;
void check(bool value, int line) { ++checks; if (!value) { std::fprintf(stderr, "DDS_CDR_FAILED line=%d\n", line); std::exit(1); } }
}
#define CHECK(value) check(bool(value), __LINE__)
int main() {
    for (const auto endian : {dds::Endianness::Little, dds::Endianness::Big}) {
        std::array<std::uint8_t, 512> actual{}, expected{};
        dds::CdrWriter writer(actual, endian);
        CHECK(writer.u8(0x5a)); CHECK(writer.u16(0x1234)); CHECK(writer.u32(0x89abcdef));
        CHECK(writer.i64(std::numeric_limits<std::int64_t>::min())); CHECK(writer.boolean(true));
        CHECK(writer.f32(1.25f)); CHECK(writer.f64(-9.5)); CHECK(writer.string("DDS sample"));
        const std::array<std::uint8_t, 4> binary{0, 128, 255, 17};
        CHECK(writer.sequence(binary));
        ucdrBuffer oracle;
        ucdr_init_buffer_origin_offset_endian(&oracle, expected.data(), expected.size(), 0, 0,
            endian == dds::Endianness::Little ? UCDR_LITTLE_ENDIANNESS : UCDR_BIG_ENDIANNESS);
        CHECK(ucdr_serialize_uint8_t(&oracle, 0x5a)); CHECK(ucdr_serialize_uint16_t(&oracle, 0x1234));
        CHECK(ucdr_serialize_uint32_t(&oracle, 0x89abcdef)); CHECK(ucdr_serialize_int64_t(&oracle, std::numeric_limits<std::int64_t>::min()));
        CHECK(ucdr_serialize_bool(&oracle, true)); CHECK(ucdr_serialize_float(&oracle, 1.25f)); CHECK(ucdr_serialize_double(&oracle, -9.5));
        CHECK(ucdr_serialize_string(&oracle, "DDS sample")); CHECK(ucdr_serialize_sequence_uint8_t(&oracle, binary.data(), static_cast<std::uint32_t>(binary.size())));
        CHECK(ucdr_buffer_length(&oracle) == writer.position()); CHECK(std::memcmp(actual.data(), expected.data(), writer.position()) == 0);
        dds::CdrReader reader(writer.written(), endian);
        std::uint8_t u8 = 0; std::uint16_t u16 = 0; std::uint32_t u32 = 0; std::int64_t i64 = 0;
        bool boolean = false; float f32 = 0; double f64 = 0; std::string_view string; dds::Bytes sequence;
        CHECK(reader.u8(u8) && u8 == 0x5a); CHECK(reader.u16(u16) && u16 == 0x1234); CHECK(reader.u32(u32) && u32 == 0x89abcdef);
        CHECK(reader.i64(i64) && i64 == std::numeric_limits<std::int64_t>::min()); CHECK(reader.boolean(boolean) && boolean);
        CHECK(reader.f32(f32) && f32 == 1.25f); CHECK(reader.f64(f64) && f64 == -9.5);
        CHECK(reader.string(string) && string == "DDS sample"); CHECK(reader.sequence(sequence) && sequence.size() == binary.size());
        CHECK(std::memcmp(sequence.data(), binary.data(), binary.size()) == 0); CHECK(reader.finish());
        for (std::size_t cut = 0; cut < writer.position(); ++cut) {
            dds::CdrReader truncated(writer.written().first(cut), endian);
            const bool complete = truncated.u8(u8) && truncated.u16(u16) && truncated.u32(u32) && truncated.i64(i64) &&
                truncated.boolean(boolean) && truncated.f32(f32) && truncated.f64(f64) && truncated.string(string) && truncated.sequence(sequence);
            CHECK(!complete); CHECK(truncated.position() <= cut); CHECK(!truncated.result());
        }
    }
    for (std::size_t size = 0; size < 48; ++size) {
        std::array<std::uint8_t, 48> bytes{};
        dds::CdrWriter writer(dds::MutableBytes(bytes).first(size));
        const auto start = writer.position();
        if (!writer.string("capacity boundary")) CHECK(writer.position() == start);
        CHECK(writer.position() <= size);
    }
    {
        const std::array<std::uint8_t, 1> invalid{2};
        dds::CdrReader reader(invalid); bool value = true;
        CHECK(!reader.boolean(value)); CHECK(reader.position() == 0 && value);
        std::array<std::uint8_t, 16> buffer{}; dds::CdrWriter writer(buffer);
        CHECK(!writer.string(std::string_view("a\0b", 3))); CHECK(writer.position() == 0);
        const std::array<char, 128> oversized{};
        dds::CdrWriter bounded(buffer);
        CHECK(!bounded.string({oversized.data(), oversized.size()}));
        CHECK(bounded.result().status == dds::Status::ResourceLimit && bounded.position() == 0);
        const std::array<std::uint8_t, 6> unterminated{2, 0, 0, 0, 'a', 'b'};
        dds::CdrReader bad(unterminated); std::string_view output = "unchanged";
        CHECK(!bad.string(output)); CHECK(output == "unchanged" && bad.position() == 0);
    }
    std::uint32_t state = 0x7283bd11;
    for (unsigned trial = 0; trial < 20000; ++trial) {
        std::array<std::uint8_t, 128> random{};
        for (auto& byte : random) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; byte = static_cast<std::uint8_t>(state); }
        const auto size = state % random.size();
        dds::CdrReader reader(dds::Bytes(random).first(size), (state & 1) ? dds::Endianness::Big : dds::Endianness::Little);
        std::string_view string; dds::Bytes sequence;
        if (state & 2) (void)reader.string(string, 127); else (void)reader.sequence(sequence, 127);
        CHECK(reader.position() <= size);
        if (reader.result()) CHECK(reader.position() >= 4);
    }
    std::printf("DDS_CDR_OK checks=%u malformed_trials=20000 endian_oracle=MicroCDR\n", checks);
}
