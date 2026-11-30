#include <dds/UdpTransport.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) {
        std::fprintf(stderr, "DDS_UDP_FAILED line=%u checks=%u\n", line, checks);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)

void datagrams(dds::AddressFamily family) {
    dds::UdpOptions options;
    options.family = family;
    options.bindHost = family == dds::AddressFamily::IPv4 ? "127.0.0.1" : "::1";
    dds::UdpTransport server, client;
    auto result = server.open(options);
    if (!result && family == dds::AddressFamily::IPv6) {
        std::puts("DDS_UDP_IPV6_SKIP host has no IPv6 loopback");
        return;
    }
    CHECK(result);
    CHECK(client.open(options));
    CHECK(server.isOpen() && client.isOpen() && !server.isSecure());
    dds::Endpoint destination, sender, resolved;
    CHECK(server.localEndpoint(destination));
    CHECK(client.localEndpoint(sender));
    CHECK(destination.valid() && sender.valid() && destination.port != sender.port);
    CHECK(client.resolve(options.bindHost, destination.port, resolved));
    CHECK(resolved == destination);
    CHECK(client.resolve(options.bindHost, 0, resolved).status == dds::Status::InvalidArgument);
    CHECK(client.resolve(std::string_view("bad\0host", 8), 1234, resolved).status == dds::Status::InvalidArgument);
    std::array<std::uint8_t, 32> output{};
    dds::Endpoint peer;
    CHECK(server.receive(output, peer, 0).status == dds::Status::Timeout);
    const std::array<std::uint8_t, 7> input{0, 128, 255, 0, 13, 10, 42};
    auto sent = client.sendTo(input, destination, 1000);
    CHECK(sent && sent.count == input.size());
    auto received = server.receive(output, peer, 1000);
    CHECK(received && received.count == input.size() && peer == sender);
    CHECK(std::equal(input.begin(), input.end(), output.begin()));
    sent = server.sendTo(dds::Bytes(output).first(received.count), peer, 1000);
    CHECK(sent && sent.count == input.size());
    received = client.receive(output, peer, 1000);
    CHECK(received && received.count == input.size() && peer == destination);

    // A zero-byte UDP datagram is data, not stream EOF. Datagram boundaries
    // survive zero length, truncation and the following complete packet.
    sent = client.sendTo({}, destination, 1000);
    CHECK(sent && sent.count == 0);
    received = server.receive(output, peer, 1000);
    CHECK(received && received.count == 0 && peer == sender);
    CHECK(client.sendTo(input, destination, 1000));
    std::array<std::uint8_t, 2> tiny{};
    received = server.receive(tiny, peer, 1000);
    CHECK(received.status == dds::Status::MessageTooLarge && received.count == 0);
    CHECK(server.receive(output, peer, 0).status == dds::Status::Timeout);
    CHECK(client.sendTo(input, destination, 1000));
    received = server.receive(output, peer, 1000);
    CHECK(received && received.count == input.size());
    CHECK(std::equal(input.begin(), input.end(), output.begin()));

    auto invalid = destination;
    invalid.port = 0;
    CHECK(client.sendTo(input, invalid, 1).status == dds::Status::InvalidArgument);
    invalid = destination;
    invalid.family = family == dds::AddressFamily::IPv4 ? dds::AddressFamily::IPv6 : dds::AddressFamily::IPv4;
    CHECK(client.sendTo(input, invalid, 1).status == dds::Status::InvalidArgument);
    const auto start = std::chrono::steady_clock::now();
    CHECK(server.receive(output, peer, 10).status == dds::Status::Timeout);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    server.close(); client.close();
    CHECK(!server.isOpen() && !client.isOpen());
    CHECK(server.receive(output, peer, 0).status == dds::Status::NotReady);
    CHECK(server.sendTo(input, destination, 0).status == dds::Status::NotReady);
    CHECK(!server.localEndpoint(peer));
    CHECK(client.open(options));
    client.close();
}
} // namespace

int main() {
    dds::UdpTransport transport;
    dds::UdpOptions invalid;
    invalid.family = static_cast<dds::AddressFamily>(99);
    CHECK(transport.open(invalid).status == dds::Status::InvalidArgument);
    CHECK(!transport.isOpen());
    invalid = {};
    invalid.bindHost = "not-a-numeric-interface";
    CHECK(!transport.open(invalid));
    CHECK(!transport.isOpen());
    datagrams(dds::AddressFamily::IPv4);
    datagrams(dds::AddressFamily::IPv6);
    std::printf("DDS_UDP_OK checks=%u\n", checks);
}
