#include <dds/Client.h>
#include <esp_heap_caps.h>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
unsigned checks = 0;
void check(bool value, unsigned line) {
    ++checks;
    if (!value) {
        std::fprintf(stderr, "DDS_FAULT_FAILED line=%u checks=%u\n", line, checks);
        std::abort();
    }
}
#define CHECK(value) check(static_cast<bool>(value), __LINE__)
void emptyHeap() {
    CHECK(fake_heap_caps_allocations.empty());
    CHECK(fake_heap_caps_sizes.empty());
}
dds::Endpoint endpoint() {
    dds::Endpoint peer;
    peer.address[0] = 127; peer.address[3] = 1; peer.port = 8888;
    return peer;
}
struct Peer final : dds::DatagramTransport {
    unsigned sends{0}, receives{0};
    dds::IoResult sendTo(dds::Bytes input, const dds::Endpoint&, std::uint32_t) noexcept override {
        ++sends;
        return {dds::Status::Ok, input.size()};
    }
    dds::IoResult receive(dds::MutableBytes, dds::Endpoint&, std::uint32_t) noexcept override {
        ++receives;
        return {dds::Status::Timeout, 0};
    }
};
dds::Config configuration() {
    dds::Config config;
    config.clientKey = 0x13572468;
    config.historyPlacement = grasp::Placement::Internal;
    return config;
}
std::size_t allocationStages() {
    emptyHeap(); fake_heap_caps_reset();
    std::size_t stages = 0;
    {
        Peer peer; dds::Client client;
        CHECK(client.configure(peer, endpoint(), configuration()));
        CHECK(client.configured() && !client.connected());
        CHECK(peer.sends == 0 && peer.receives == 0);
        stages = fake_heap_caps_attempts;
        CHECK(stages >= 4);
    }
    emptyHeap();
    return stages;
}
void failures(std::size_t stages) {
    for (std::size_t stage = 1; stage <= stages; ++stage) {
        emptyHeap(); fake_heap_caps_reset(); fake_heap_caps_fail_at_attempt = stage;
        {
            Peer peer; dds::Client client;
            const auto result = client.configure(peer, endpoint(), configuration());
            CHECK(result.status == dds::Status::NoMemory);
            CHECK(!client.configured() && !client.connected());
            CHECK(peer.sends == 0 && peer.receives == 0);
            client.reset();
            CHECK(!client.configured());
        }
        emptyHeap();
    }
    emptyHeap(); fake_heap_caps_reset();
    {
        Peer peer; dds::Client client;
        auto config = configuration();
        config.historyPlacement = grasp::Placement::RequireExternal;
        fake_heap_caps_external_total = 0;
        CHECK(client.configure(peer, endpoint(), config).status == dds::Status::NoMemory);
        CHECK(!client.configured() && peer.sends == 0);
    }
    emptyHeap();
}
void invalidArguments() {
    fake_heap_caps_reset();
    {
        Peer peer; dds::Client client;
        const auto before = fake_heap_caps_attempts;
        auto config = configuration(); config.clientKey = 0;
        CHECK(client.configure(peer, endpoint(), config).status == dds::Status::InvalidArgument);
        CHECK(fake_heap_caps_attempts == before);
        config = configuration(); config.mtu = 0;
        CHECK(client.configure(peer, endpoint(), config).status == dds::Status::InvalidArgument);
        CHECK(fake_heap_caps_attempts == before);
        config = configuration(); config.historySlots = 3;
        CHECK(client.configure(peer, endpoint(), config).status == dds::Status::InvalidArgument);
        CHECK(fake_heap_caps_attempts == before);
        auto invalid = endpoint(); invalid.port = 0;
        CHECK(client.configure(peer, invalid, configuration()).status == dds::Status::InvalidArgument);
        CHECK(fake_heap_caps_attempts == before && peer.sends == 0 && peer.receives == 0);
    }
    emptyHeap();
}
void ownership() {
    for (unsigned cycle = 0; cycle < 256; ++cycle) {
        fake_heap_caps_reset();
        {
            Peer peer; dds::Client client;
            auto config = configuration(); config.clientKey += cycle;
            CHECK(client.configure(peer, endpoint(), config));
            CHECK(client.configured() && !client.connected());
            const auto allocations = fake_heap_caps_allocations.size();
            const auto before = fake_heap_caps_attempts;
            const std::array<std::uint8_t, 4> sample{0, 128, 255, 0};
            CHECK(client.publishCdr({dds::EntityKind::DataWriter, 1}, sample).status == dds::Status::NotReady);
            CHECK(client.poll(0).status == dds::Status::NotReady);
            CHECK(peer.sends == 0 && peer.receives == 0);
            CHECK(fake_heap_caps_attempts == before && fake_heap_caps_allocations.size() == allocations);
            client.reset();
            CHECK(!client.configured() && !client.connected());
            CHECK(fake_heap_caps_allocations.size() < allocations);
            CHECK(client.configure(peer, endpoint(), config));
            CHECK(client.configured() && !client.connected() && peer.sends == 0);
        }
        emptyHeap();
    }
}
} // namespace
int main() {
    const auto stages = allocationStages();
    failures(stages); invalidArguments(); ownership();
    std::printf("DDS_FAULT_OK checks=%u allocation_stages=%zu ownership_cycles=256\n", checks, stages);
}
