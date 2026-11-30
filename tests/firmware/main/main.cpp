#include <Dds.h>
#include <dds/UdpTransport.h>
#include <Grasp.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <uxr/client/util/time.h>
#include <algorithm>
#include <array>
#include <cstdlib>

namespace {
unsigned checks = 0;
void require(bool condition, const char* expression, int line) {
    ++checks;
    if (!condition) {
        ESP_LOGE("dds_tests", "DDS_FIRMWARE_FAILED line=%d expression=%s", line, expression);
        std::abort();
    }
}
#define CHECK(expression) require(bool(expression), #expression, __LINE__)

constexpr std::array<std::uint8_t, 4> octets{0, 128, 255, 10};
bool readSample(dds::Bytes bytes, dds::Endianness endian) {
    dds::CdrReader reader(bytes, endian);
    std::uint8_t first = 0;
    std::uint32_t integer = 0;
    bool truth = false;
    std::int16_t signedValue = 0;
    std::uint64_t wide = 0;
    float narrowFloat = 0;
    double wideFloat = 0;
    std::string_view string;
    dds::Bytes sequence, raw;
    return reader.u8(first) && first == 0x12 && reader.u32(integer) && integer == 0x12345678 &&
        reader.boolean(truth) && truth && reader.i16(signedValue) && signedValue == -3 &&
        reader.u64(wide) && wide == 0xfedcba9876543210ull && reader.f32(narrowFloat) && narrowFloat == 1.5f &&
        reader.f64(wideFloat) && wideFloat == -2.25 && reader.string(string) && string == "esp-os" &&
        reader.sequence(sequence) && sequence.size() == octets.size() &&
        std::equal(sequence.begin(), sequence.end(), octets.begin()) && reader.octets(4, raw) &&
        raw.size() == octets.size() && std::equal(raw.begin(), raw.end(), octets.begin()) && bool(reader.finish());
}

void cdrContracts() {
    for (auto endian : {dds::Endianness::Little, dds::Endianness::Big}) {
        std::array<std::uint8_t, 128> storage{};
        dds::CdrWriter writer(storage, endian);
        CHECK(writer.u8(0x12)); CHECK(writer.u32(0x12345678)); CHECK(writer.boolean(true));
        CHECK(writer.i16(-3)); CHECK(writer.u64(0xfedcba9876543210ull));
        CHECK(writer.f32(1.5f)); CHECK(writer.f64(-2.25)); CHECK(writer.string("esp-os"));
        CHECK(writer.sequence(octets)); CHECK(writer.octets(octets)); CHECK(writer.result());
        CHECK(writer.position() == writer.written().size());
        CHECK(storage[1] == 0 && storage[2] == 0 && storage[3] == 0);
        CHECK(storage[4] == (endian == dds::Endianness::Little ? 0x78 : 0x12));
        CHECK(storage[7] == (endian == dds::Endianness::Little ? 0x12 : 0x78));
        CHECK(readSample(writer.written(), endian));
        for (std::size_t cut = 0; cut < writer.written().size(); ++cut)
            CHECK(!readSample(writer.written().first(cut), endian));
    }
    std::array<std::uint8_t, 3> shortStorage{0xaa, 0xaa, 0xaa};
    dds::CdrWriter shortWriter(shortStorage);
    CHECK(!shortWriter.u64(99)); CHECK(shortWriter.position() == 0);
    CHECK(shortStorage[0] == 0xaa && shortStorage[2] == 0xaa);
    CHECK(!shortWriter.u8(1)); CHECK(shortWriter.position() == 0);
    dds::CdrReader invalidBoolean(dds::bytes("\2"));
    bool flag = false;
    CHECK(!invalidBoolean.boolean(flag)); CHECK(invalidBoolean.position() == 0);
    std::array<std::uint8_t, 32> storage{};
    dds::CdrWriter nulWriter(storage);
    CHECK(!nulWriter.string(std::string_view("a\0b", 3))); CHECK(nulWriter.position() == 0);
    ESP_LOGI("dds_tests", "DDS_CDR_OK checks=%u", checks);
}

struct NoAgent final : dds::DatagramTransport {
    unsigned sends = 0;
    dds::IoResult sendTo(dds::Bytes data, const dds::Endpoint&, std::uint32_t) noexcept override {
        ++sends; return {dds::Status::Ok, data.size()};
    }
    dds::IoResult receive(dds::MutableBytes, dds::Endpoint&, std::uint32_t timeoutMs) noexcept override {
        if (timeoutMs) vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(timeoutMs)));
        return {dds::Status::Timeout, 0};
    }
};

dds::Endpoint peer() {
    dds::Endpoint endpoint;
    endpoint.address[0] = 127; endpoint.address[3] = 1; endpoint.port = 8888;
    return endpoint;
}
dds::Config configuration() {
    dds::Config config;
    config.clientKey = 0x12345678;
    config.rpcTimeoutMs = 50;
    config.sessionAttempts = 1;
    return config;
}

// Independent literal XRCE peer. It has no sockets and allocates no memory.
// Entity RPCs exercise protocol/status mechanics, not the agent's XML schema.
struct ScriptedAgent final : dds::DatagramTransport {
    struct Packet { std::array<std::uint8_t, 64> data{}; std::size_t size{0}; bool wrongPeer{false}; };
    std::array<Packet, 8> pending{};
    std::size_t head{0}, count{0};
    std::uint16_t bestEffortSequence{0};
    unsigned creates{0}, writes{0}, readRequests{0};
    void push(dds::Bytes data, bool wrongPeer = false) {
        CHECK(count < pending.size()); CHECK(data.size() <= pending[0].data.size());
        auto& packet = pending[(head + count++) % pending.size()];
        std::copy(data.begin(), data.end(), packet.data.begin()); packet.size = data.size(); packet.wrongPeer = wrongPeer;
    }
    void acknowledge(std::uint8_t stream, std::uint16_t sequence) {
        const auto next = static_cast<std::uint16_t>(sequence + 1);
        const std::array<std::uint8_t, 13> ack{0x81, 0, 0, 0, 10, 1, 5, 0,
            static_cast<std::uint8_t>(next), static_cast<std::uint8_t>(next >> 8), 0, 0, stream};
        push(ack);
    }
    void status(dds::Bytes base, bool session) {
        std::array<std::uint8_t, 14> reply{0x81, static_cast<std::uint8_t>(session ? 0 : 1),
            static_cast<std::uint8_t>(bestEffortSequence), static_cast<std::uint8_t>(bestEffortSequence >> 8), 5, 1, 6, 0};
        if (!session) ++bestEffortSequence;
        std::copy_n(base.begin(), 4, reply.begin() + 8); push(reply);
    }
    dds::IoResult sendTo(dds::Bytes data, const dds::Endpoint&, std::uint32_t) noexcept override {
        if (data.size() < 8) return {dds::Status::TransportError, 0};
        const std::size_t header = data[0] < 0x80 ? 8 : 4;
        if (data.size() < header + 4) return {dds::Status::TransportError, 0};
        const auto sequence = static_cast<std::uint16_t>(data[2] | (static_cast<unsigned>(data[3]) << 8));
        if (data[1] >= 0x80) acknowledge(data[1], sequence);
        for (std::size_t offset = header; offset + 4 <= data.size();) {
            const auto id = data[offset];
            const auto size = static_cast<std::size_t>(data[offset + 2] | (static_cast<unsigned>(data[offset + 3]) << 8));
            if (size > data.size() - offset - 4) return {dds::Status::TransportError, 0};
            const auto body = data.subspan(offset + 4, size);
            if (id == 0) {
                const std::array<std::uint8_t, 19> login{0x81, 0, 0, 0, 4, 1, 11, 0, 0, 0,
                    0x58, 0x52, 0x43, 0x45, 1, 0, 1, 15, 0};
                push(login, true); push(login);
            } else if ((id == 1 || id == 3 || id == 8) && body.size() >= 4) {
                const bool session = body[2] == 0xff && body[3] == 0xfe;
                status(body, session);
                if (id == 1) ++creates;
                if (id == 8) {
                    ++readRequests;
                    std::array<std::uint8_t, 16> sample{0x81, 1, static_cast<std::uint8_t>(bestEffortSequence),
                        static_cast<std::uint8_t>(bestEffortSequence >> 8), 9, 1, 8, 0};
                    ++bestEffortSequence;
                    std::copy_n(body.begin(), 4, sample.begin() + 8); sample[12] = 77; push(sample);
                }
            } else if (id == 7) ++writes;
            offset += 4 + size;
            offset = (offset + 3) & ~std::size_t{3};
        }
        return {dds::Status::Ok, data.size()};
    }
    dds::IoResult receive(dds::MutableBytes output, dds::Endpoint& source, std::uint32_t timeoutMs) noexcept override {
        if (!count) {
            if (timeoutMs) vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(timeoutMs)));
            return {dds::Status::Timeout, 0};
        }
        const auto packet = pending[head]; head = (head + 1) % pending.size(); --count;
        if (packet.size > output.size()) return {dds::Status::MessageTooLarge, 0};
        std::copy_n(packet.data.begin(), packet.size, output.begin()); source = peer();
        if (packet.wrongPeer) ++source.port;
        return {dds::Status::Ok, packet.size};
    }
};

struct ReceivedSample { dds::Client* client; unsigned count{0}; bool copied{false}, reentryBusy{false}; };
void onSample(const dds::SampleView& sample, void* context) noexcept {
    auto& state = *static_cast<ReceivedSample*>(context);
    ++state.count;
    std::uint32_t value = 0;
    dds::CdrReader reader(sample.cdr);
    state.copied = sample.reader == dds::Entity{dds::EntityKind::DataReader, 3} && reader.u32(value) &&
        value == 77 && bool(reader.finish()) && sample.reliability == dds::Reliability::BestEffort;
    state.reentryBusy = state.client->poll(0).status == dds::Status::Busy;
}

void protocolContracts() {
    ScriptedAgent agent;
    dds::Client client;
    auto config = configuration(); config.rpcTimeoutMs = 100;
    CHECK(client.configure(agent, peer(), config)); CHECK(client.connect()); CHECK(client.connected());
    ReceivedSample sample{&client}; CHECK(client.setDataHandler(onSample, &sample));
    const dds::Entity participant{dds::EntityKind::Participant, 1};
    const dds::Entity publisher{dds::EntityKind::Publisher, 1};
    const dds::Entity writer{dds::EntityKind::DataWriter, 2};
    const dds::Entity subscriber{dds::EntityKind::Subscriber, 1};
    const dds::Entity reader{dds::EntityKind::DataReader, 3};
    CHECK(client.createXml(participant, {}, "<dds><participant><rtps><name>fixture</name></rtps></participant></dds>"));
    CHECK(client.createReference(publisher, participant, "publisher-profile").status == dds::Status::Unsupported);
    CHECK(client.createXml(publisher, participant, ""));
    CHECK(client.createReference(writer, publisher, "writer-profile"));
    CHECK(client.createXml(subscriber, participant, ""));
    CHECK(client.createReference(reader, subscriber, "reader-profile"));
    CHECK(agent.creates == 5);
    CHECK(client.publishCdr(writer, octets, dds::Reliability::BestEffort));
    CHECK(client.publishCdr(writer, octets, dds::Reliability::Reliable)); CHECK(agent.writes == 2);
    dds::ReadOptions read; read.reliability = dds::Reliability::BestEffort;
    CHECK(client.requestData(reader, read)); CHECK(client.poll(10));
    CHECK(agent.readRequests == 1); CHECK(sample.count == 1 && sample.copied && sample.reentryBusy);
    CHECK(client.deleteEntity(writer)); CHECK(client.disconnect()); CHECK(!client.connected());
    ESP_LOGI("dds_tests", "DDS_SESSION_OK checks=%u", checks);
}

void clientGuards() {
    NoAgent transport;
    dds::Client client;
    CHECK(!client.configured()); CHECK(!client.connected());
    CHECK(!client.connect()); CHECK(!client.poll()); (void)client.disconnect(); CHECK(!client.connected());
    auto config = configuration();
    auto invalid = config; invalid.clientKey = 0;
    CHECK(!client.configure(transport, peer(), invalid));
    invalid = config; invalid.mtu = 127;
    CHECK(!client.configure(transport, peer(), invalid));
    invalid = config; invalid.historySlots = 3;
    CHECK(!client.configure(transport, peer(), invalid));
    CHECK(client.configure(transport, peer(), config));
    CHECK(client.configured()); CHECK(!client.connected()); CHECK(transport.sends == 0);
    const dds::Entity participant{dds::EntityKind::Participant, 1};
    const dds::Entity writer{dds::EntityKind::DataWriter, 1};
    const dds::Entity reader{dds::EntityKind::DataReader, 1};
    CHECK(!client.createXml(participant, {}, "<dds/>"));
    CHECK(!client.createReference(participant, {}, "profile"));
    CHECK(!client.deleteEntity(participant)); CHECK(!client.publishCdr(writer, octets));
    CHECK(!client.requestData(reader)); CHECK(!client.cancelData(reader));
    CHECK(transport.sends == 0);
    client.reset(); CHECK(!client.configured()); CHECK(!client.connected());
    config.historyPlacement = grasp::Placement::RequireExternal;
    const auto external = client.configure(transport, peer(), config);
    CHECK(!external && external.status == dds::Status::NoMemory);
    ESP_LOGI("dds_tests", "DDS_CLIENT_GUARDS_OK checks=%u", checks);
}

void portGuards() {
    dds::UdpTransport transport;
    dds::Endpoint endpoint;
    std::array<std::uint8_t, 16> storage{};
    CHECK(!transport.isOpen()); CHECK(!transport.isSecure());
    CHECK(!transport.localEndpoint(endpoint)); CHECK(!transport.resolve("127.0.0.1", 8888, endpoint));
    CHECK(transport.sendTo(octets, peer(), 0).status == dds::Status::NotReady);
    CHECK(transport.receive(storage, endpoint, 0).status == dds::Status::NotReady);
    dds::UdpOptions invalid; invalid.family = static_cast<dds::AddressFamily>(0);
    CHECK(!transport.open(invalid)); CHECK(!transport.isOpen());
    transport.close(); transport.close();
    const auto start = uxr_millis(); const auto nanos = uxr_nanos();
    CHECK(start >= 0 && nanos >= 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    CHECK(uxr_millis() >= start + 10); CHECK(uxr_nanos() >= nanos);
    ESP_LOGI("dds_tests", "DDS_PORT_GUARDS_OK checks=%u", checks);
}

void ownershipCycle() {
    NoAgent transport;
    dds::Client client;
    CHECK(client.configure(transport, peer(), configuration()));
    CHECK(client.configured()); CHECK(transport.sends == 0);
    client.reset(); CHECK(!client.configured());
}
} // namespace

extern "C" void app_main() {
    cdrContracts(); clientGuards(); portGuards(); protocolContracts();
    ownershipCycle();
    CHECK(heap_caps_check_integrity_all(true));
    const auto before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (unsigned cycle = 0; cycle < 20; ++cycle) {
        ownershipCycle(); CHECK(heap_caps_check_integrity_all(true));
    }
    const auto after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    CHECK(after == before);
    ESP_LOGI("dds_tests", "DDS_HEAP_OK before=%u after=%u cycles=20 stack_free=%u", static_cast<unsigned>(before),
        static_cast<unsigned>(after), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    ESP_LOGI("dds_tests", "DDS_FIRMWARE_DONE checks=%u", checks);
}
