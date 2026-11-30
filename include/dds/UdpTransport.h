#pragma once
#include "Transport.h"
#include <string_view>

namespace dds {
struct UdpOptions {
    AddressFamily family{AddressFamily::IPv4};
    // Empty binds the wildcard address. Otherwise use a numeric interface IP.
    std::string_view bindHost{};
    std::uint16_t bindPort{0}; // Zero asks the OS for an ephemeral port.
    bool reuseAddress{false};
};

// Native Winsock/POSIX and ESP-IDF lwIP UDP. Single externally serialized owner.
// Datagram truncation is reported and never presented as a complete message.
// UDP is unencrypted; this adapter does not implement DTLS or DDS Security.
class UdpTransport final : public DatagramTransport {
    std::intptr_t socket_{-1};
    AddressFamily family_{AddressFamily::IPv4};
    bool startup_{false};
public:
    UdpTransport() noexcept = default;
    ~UdpTransport() noexcept override;
    UdpTransport(const UdpTransport&) = delete;
    UdpTransport& operator=(const UdpTransport&) = delete;
    [[nodiscard]] Result open(const UdpOptions& options = {}) noexcept;
    void close() noexcept;
    [[nodiscard]] bool isOpen() const noexcept { return socket_ != -1; }
    // Open first. Resolver calls may block separately from datagram deadlines.
    [[nodiscard]] Result resolve(std::string_view host, std::uint16_t port, Endpoint& output) const noexcept;
    [[nodiscard]] Result localEndpoint(Endpoint& output) const noexcept;
    IoResult sendTo(Bytes input, const Endpoint& peer, std::uint32_t timeoutMs) noexcept override;
    IoResult receive(MutableBytes output, Endpoint& peer, std::uint32_t timeoutMs) noexcept override;
};
} // namespace dds
