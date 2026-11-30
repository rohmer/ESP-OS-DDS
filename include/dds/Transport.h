#pragma once
#include "Types.h"
#include <array>

namespace dds {
enum class AddressFamily : std::uint8_t { IPv4 = 4, IPv6 = 6 };
// Numeric network address, in network-byte order. IPv4 uses the first four
// bytes. IPv6 link-local scope is part of an endpoint's identity.
struct Endpoint {
    AddressFamily family{AddressFamily::IPv4};
    std::array<std::uint8_t, 16> address{};
    std::uint16_t port{0};
    std::uint32_t scopeId{0};
    [[nodiscard]] bool valid() const noexcept {
        return port && (family == AddressFamily::IPv4 || family == AddressFamily::IPv6);
    }
    [[nodiscard]] bool multicast() const noexcept {
        return family == AddressFamily::IPv6 ? address[0] == 0xff :
            ((address[0] & 0xf0) == 0xe0 || (address[0] == 255 && address[1] == 255 && address[2] == 255 && address[3] == 255));
    }
    friend bool operator==(const Endpoint& a, const Endpoint& b) noexcept {
        if (a.family != b.family || a.port != b.port) return false;
        if (a.family == AddressFamily::IPv6 && a.scopeId != b.scopeId) return false;
        const auto size = a.family == AddressFamily::IPv4 ? 4u : 16u;
        for (unsigned i = 0; i < size; ++i) if (a.address[i] != b.address[i]) return false;
        return true;
    }
};
struct IoResult {
    Status status{Status::Ok};
    std::size_t count{0};
    [[nodiscard]] explicit operator bool() const noexcept { return status == Status::Ok; }
};
// Datagram boundaries are mandatory. A successful send writes the entire
// datagram; a truncated receive must fail rather than expose a partial message.
// A DDS-XRCE client borrows this transport; the application owns its lifetime.
class DatagramTransport {
public:
    virtual ~DatagramTransport() = default;
    [[nodiscard]] virtual IoResult sendTo(Bytes data, const Endpoint& peer, std::uint32_t timeoutMs) noexcept = 0;
    [[nodiscard]] virtual IoResult receive(MutableBytes output, Endpoint& peer, std::uint32_t timeoutMs) noexcept = 0;
    [[nodiscard]] virtual bool isSecure() const noexcept { return false; }
};
} // namespace dds
