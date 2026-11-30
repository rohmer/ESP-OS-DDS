#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace dds {
using Bytes = std::span<const std::uint8_t>;
using MutableBytes = std::span<std::uint8_t>;
enum class Status : std::uint8_t {
    Ok, Timeout, InvalidArgument, Malformed, Unsupported, NoMemory,
    TransportError, NotReady, Busy, ResourceLimit, AgentError, SessionLost, MessageTooLarge
};
struct Result {
    Status status{Status::Ok};
    const char* message{"ok"};
    std::uint8_t agentStatus{0};
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return status == Status::Ok; }
    [[nodiscard]] static constexpr Result success() noexcept { return {}; }
    [[nodiscard]] static constexpr Result failure(Status status, const char* message, std::uint8_t agentStatus = 0) noexcept {
        return {status, message, agentStatus};
    }
};
enum class EntityKind : std::uint8_t { Invalid, Participant, Topic, Publisher, Subscriber, DataWriter, DataReader };
struct Entity {
    EntityKind kind{EntityKind::Invalid};
    std::uint16_t id{0};
    [[nodiscard]] constexpr bool valid() const noexcept {
        return kind >= EntityKind::Participant && kind <= EntityKind::DataReader && id > 0 && id <= 0x0fff;
    }
    friend constexpr bool operator==(const Entity&, const Entity&) noexcept = default;
};
enum class Reliability : std::uint8_t { BestEffort, Reliable };
enum class CreationMode : std::uint8_t { Create, Reuse, Replace };
[[nodiscard]] inline Bytes bytes(std::string_view value) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}
[[nodiscard]] inline std::string_view text(Bytes value) noexcept {
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
} // namespace dds
