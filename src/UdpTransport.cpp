#include <dds/UdpTransport.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif

namespace dds {
namespace {
#if defined(_WIN32)
using Socket = SOCKET;
using SockLength = int;
int lastError() noexcept { return WSAGetLastError(); }
bool wouldBlock(int error) noexcept { return error == WSAEWOULDBLOCK; }
bool interrupted(int error) noexcept { return error == WSAEINTR; }
void release(Socket socket) noexcept { (void)closesocket(socket); }
bool nonblocking(Socket socket) noexcept { u_long on = 1; return ioctlsocket(socket, FIONBIO, &on) == 0; }
#else
using Socket = int;
using SockLength = socklen_t;
int lastError() noexcept { return errno; }
bool wouldBlock(int error) noexcept { return error == EAGAIN || error == EWOULDBLOCK; }
bool interrupted(int error) noexcept { return error == EINTR; }
void release(Socket socket) noexcept { (void)::close(socket); }
bool nonblocking(Socket socket) noexcept {
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif
std::uint64_t nowMs() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
enum class Ready { Yes, Timeout, Error };
Ready wait(Socket socket, bool writing, std::uint64_t deadline) noexcept {
    for (;;) {
        fd_set readers, writers;
        FD_ZERO(&readers); FD_ZERO(&writers);
        if (writing) FD_SET(socket, &writers); else FD_SET(socket, &readers);
        const auto now = nowMs();
        const auto left = now >= deadline ? 0 : std::min<std::uint64_t>(deadline - now, 1000000);
        timeval timeout{static_cast<long>(left / 1000), static_cast<long>((left % 1000) * 1000)};
        const int result = select(
#if defined(_WIN32)
            0,
#else
            socket + 1,
#endif
            &readers, &writers, nullptr, &timeout);
        if (result > 0) return Ready::Yes;
        if (result == 0 && nowMs() >= deadline) return Ready::Timeout;
        if (result < 0 && !interrupted(lastError())) return Ready::Error;
        if (nowMs() >= deadline) return Ready::Timeout;
    }
}
bool toAddress(const Endpoint& endpoint, sockaddr_storage& output, SockLength& length) noexcept {
    output = {};
    if (endpoint.family == AddressFamily::IPv4) {
        auto& address = reinterpret_cast<sockaddr_in&>(output);
        address.sin_family = AF_INET; address.sin_port = htons(endpoint.port);
        std::memcpy(&address.sin_addr, endpoint.address.data(), 4);
        length = sizeof(address); return true;
    }
    if (endpoint.family == AddressFamily::IPv6) {
        auto& address = reinterpret_cast<sockaddr_in6&>(output);
        address.sin6_family = AF_INET6; address.sin6_port = htons(endpoint.port);
        address.sin6_scope_id = endpoint.scopeId;
        std::memcpy(&address.sin6_addr, endpoint.address.data(), 16);
        length = sizeof(address); return true;
    }
    return false;
}
bool fromAddress(const sockaddr_storage& input, SockLength length, Endpoint& output) noexcept {
    Endpoint candidate;
    if (input.ss_family == AF_INET && length >= static_cast<SockLength>(sizeof(sockaddr_in))) {
        const auto& address = reinterpret_cast<const sockaddr_in&>(input);
        candidate.family = AddressFamily::IPv4; candidate.port = ntohs(address.sin_port);
        std::memcpy(candidate.address.data(), &address.sin_addr, 4);
    } else if (input.ss_family == AF_INET6 && length >= static_cast<SockLength>(sizeof(sockaddr_in6))) {
        const auto& address = reinterpret_cast<const sockaddr_in6&>(input);
        candidate.family = AddressFamily::IPv6; candidate.port = ntohs(address.sin6_port);
        candidate.scopeId = address.sin6_scope_id;
        std::memcpy(candidate.address.data(), &address.sin6_addr, 16);
    } else return false;
    output = candidate; return true;
}
} // namespace

UdpTransport::~UdpTransport() noexcept { close(); }
void UdpTransport::close() noexcept {
    if (isOpen()) release(static_cast<Socket>(socket_));
    socket_ = -1;
#if defined(_WIN32)
    if (startup_) (void)WSACleanup();
#endif
    startup_ = false;
}
Result UdpTransport::open(const UdpOptions& options) noexcept {
    close();
    if ((options.family != AddressFamily::IPv4 && options.family != AddressFamily::IPv6) ||
        options.bindHost.size() > 63 || options.bindHost.find('\0') != std::string_view::npos)
        return Result::failure(Status::InvalidArgument, "invalid UDP bind address");
#if defined(_WIN32)
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        return Result::failure(Status::TransportError, "Winsock startup failed");
    startup_ = true;
#endif
    const int family = options.family == AddressFamily::IPv4 ? AF_INET : AF_INET6;
    const Socket socket = ::socket(family, SOCK_DGRAM, IPPROTO_UDP);
#if defined(_WIN32)
    if (socket == INVALID_SOCKET) {
#else
    if (socket < 0) {
#endif
        close(); return Result::failure(Status::TransportError, "UDP socket creation failed");
    }
    socket_ = static_cast<std::intptr_t>(socket); family_ = options.family;
#if !defined(_WIN32)
    if (socket >= FD_SETSIZE) {
        close(); return Result::failure(Status::ResourceLimit, "UDP descriptor exceeds select capacity");
    }
#endif
    if (options.reuseAddress) {
        const int yes = 1;
        if (setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes)) != 0) {
            close(); return Result::failure(Status::TransportError, "UDP reuse-address setup failed");
        }
    }
#if defined(IPV6_V6ONLY)
    if (family == AF_INET6) {
        const int yes = 1;
        if (setsockopt(socket, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&yes), sizeof(yes)) != 0) {
            close(); return Result::failure(Status::TransportError, "IPv6-only UDP setup failed");
        }
    }
#endif
    Endpoint endpoint; endpoint.family = options.family; endpoint.port = options.bindPort;
    if (!options.bindHost.empty()) {
        std::array<char, 64> host{};
        std::memcpy(host.data(), options.bindHost.data(), options.bindHost.size());
        if (inet_pton(family, host.data(), endpoint.address.data()) != 1) {
            close(); return Result::failure(Status::InvalidArgument, "UDP bind host must be a numeric IP");
        }
    }
    sockaddr_storage address{}; SockLength length = 0;
    if (!toAddress(endpoint, address, length) ||
        ::bind(socket, reinterpret_cast<const sockaddr*>(&address), length) != 0 || !nonblocking(socket)) {
        close(); return Result::failure(Status::TransportError, "UDP bind/nonblocking setup failed");
    }
    return Result::success();
}
Result UdpTransport::resolve(std::string_view host, std::uint16_t port, Endpoint& output) const noexcept {
    if (!isOpen()) return Result::failure(Status::NotReady, "open UDP transport before resolving");
    if (host.empty() || host.size() > 253 || host.find('\0') != std::string_view::npos || port == 0)
        return Result::failure(Status::InvalidArgument, "invalid UDP peer");
    std::array<char, 254> name{}; std::memcpy(name.data(), host.data(), host.size());
    std::array<char, 6> service{};
    (void)std::snprintf(service.data(), service.size(), "%u", static_cast<unsigned>(port));
    addrinfo hints{}; hints.ai_family = family_ == AddressFamily::IPv4 ? AF_INET : AF_INET6;
    hints.ai_socktype = SOCK_DGRAM; hints.ai_protocol = IPPROTO_UDP;
    addrinfo* addresses = nullptr;
    if (getaddrinfo(name.data(), service.data(), &hints, &addresses) != 0)
        return Result::failure(Status::TransportError, "UDP name resolution failed");
    bool found = false;
    for (auto* address = addresses; address && !found; address = address->ai_next) {
        sockaddr_storage candidate{};
        if (address->ai_addrlen <= sizeof(candidate)) {
            std::memcpy(&candidate, address->ai_addr, address->ai_addrlen);
            Endpoint peer;
            found = fromAddress(candidate, static_cast<SockLength>(address->ai_addrlen), peer) && peer.valid();
            if (found) output = peer;
        }
    }
    freeaddrinfo(addresses);
    return found ? Result::success() : Result::failure(Status::InvalidArgument, "no usable UDP peer address");
}
Result UdpTransport::localEndpoint(Endpoint& output) const noexcept {
    if (!isOpen()) return Result::failure(Status::NotReady, "UDP transport is closed");
    sockaddr_storage address{}; SockLength length = sizeof(address);
    if (getsockname(static_cast<Socket>(socket_), reinterpret_cast<sockaddr*>(&address), &length) != 0 ||
        !fromAddress(address, length, output))
        return Result::failure(Status::TransportError, "UDP local address query failed");
    return Result::success();
}
IoResult UdpTransport::sendTo(Bytes input, const Endpoint& peer, std::uint32_t timeoutMs) noexcept {
    if (!isOpen()) return {Status::NotReady, 0};
    if (!peer.valid() || peer.family != family_ || input.size() > 65507) return {Status::InvalidArgument, 0};
    sockaddr_storage address{}; SockLength length = 0;
    if (!toAddress(peer, address, length)) return {Status::InvalidArgument, 0};
    const auto socket = static_cast<Socket>(socket_);
    const auto deadline = nowMs() + timeoutMs;
    for (;;) {
        const int sent = static_cast<int>(::sendto(socket, reinterpret_cast<const char*>(input.data()),
            static_cast<int>(input.size()), 0, reinterpret_cast<const sockaddr*>(&address), length));
        if (sent >= 0) return static_cast<std::size_t>(sent) == input.size() ? IoResult{Status::Ok, input.size()} : IoResult{Status::TransportError, 0};
        const auto error = lastError();
        if (!wouldBlock(error) && !interrupted(error)) return {Status::TransportError, 0};
        if (nowMs() >= deadline) return {Status::Timeout, 0};
        const auto ready = wait(socket, true, deadline);
        if (ready != Ready::Yes) return {ready == Ready::Timeout ? Status::Timeout : Status::TransportError, 0};
    }
}
IoResult UdpTransport::receive(MutableBytes output, Endpoint& peer, std::uint32_t timeoutMs) noexcept {
    if (!isOpen()) return {Status::NotReady, 0};
    if (output.empty() || output.size() > 65507) return {Status::InvalidArgument, 0};
    const auto socket = static_cast<Socket>(socket_);
    const auto deadline = nowMs() + timeoutMs;
    for (;;) {
        sockaddr_storage address{}; SockLength length = sizeof(address);
#if defined(_WIN32)
        const int received = ::recvfrom(socket, reinterpret_cast<char*>(output.data()),
            static_cast<int>(output.size()), 0, reinterpret_cast<sockaddr*>(&address), &length);
        const bool truncated = false; // Winsock reports WSAEMSGSIZE below.
#else
        iovec vector{output.data(), output.size()};
        msghdr message{};
        message.msg_name = &address; message.msg_namelen = length;
        message.msg_iov = &vector; message.msg_iovlen = 1;
        const int received = static_cast<int>(::recvmsg(socket, &message, 0));
        length = message.msg_namelen;
        const bool truncated = (message.msg_flags & MSG_TRUNC) != 0;
#endif
        if (received >= 0) {
            if (truncated || static_cast<std::size_t>(received) > output.size()) return {Status::MessageTooLarge, 0};
            if (!fromAddress(address, length, peer)) return {Status::TransportError, 0};
            return {Status::Ok, static_cast<std::size_t>(received)};
        }
        const auto error = lastError();
#if defined(_WIN32)
        if (error == WSAEMSGSIZE) return {Status::MessageTooLarge, 0};
#endif
        if (!wouldBlock(error) && !interrupted(error)) return {Status::TransportError, 0};
        if (nowMs() >= deadline) return {Status::Timeout, 0};
        const auto ready = wait(socket, false, deadline);
        if (ready != Ready::Yes) return {ready == Ready::Timeout ? Status::Timeout : Status::TransportError, 0};
    }
}
} // namespace dds
