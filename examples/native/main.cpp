#include <Dds.h>
#include <dds/UdpTransport.h>
#include <array>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {
bool check(dds::Result result, const char* operation) {
    if (result) return true;
    std::fprintf(stderr, "%s: %s (status=%u agent=0x%02x)\n", operation, result.message,
        static_cast<unsigned>(result.status), static_cast<unsigned>(result.agentStatus));
    return false;
}
bool number(std::string_view text, std::uint32_t& output) {
    int base = 10;
    if (text.starts_with("0x")) { text.remove_prefix(2); base = 16; }
    const auto parsed = std::from_chars(text.data(), text.data()+text.size(), output, base);
    return parsed.ec == std::errc{} && parsed.ptr == text.data()+text.size() && !text.empty();
}
struct Received {
    bool valid{false};
    std::uint32_t index{0};
    std::array<char, 2048> text{};
    std::size_t size{0};
};
void sample(const dds::SampleView& data, void* context) noexcept {
    auto& output = *static_cast<Received*>(context);
    dds::CdrReader reader(data.cdr);
    std::uint32_t index = 0;
    std::string_view message;
    if (!reader.u32(index) || !reader.string(message, output.text.size()) || !reader.finish() || message.size() > output.text.size()) return;
    if (!message.empty()) std::memcpy(output.text.data(), message.data(), message.size());
    output.size = message.size(); output.index = index; output.valid = true;
    // Copy before returning; the callback's CDR scratch is reused by the client.
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4 || argc > 8) {
        std::fprintf(stderr, "Usage: dds_example HOST PORT UNIQUE_CLIENT_KEY [reliable|best-effort [TEXT [DOMAIN [MTU]]]]\n");
        return 2;
    }
    std::uint32_t port = 0, key = 0, domain = 0, mtu = 512;
    if (!number(argv[2], port) || !port || port > 65535 || !number(argv[3], key) || !key ||
        (argc > 6 && (!number(argv[6], domain) || domain > 232)) ||
        (argc > 7 && !number(argv[7], mtu)) || mtu < 128 || mtu > 1024) return 2;
    dds::Reliability reliability = dds::Reliability::Reliable;
    if (argc > 4) {
        if (std::string_view(argv[4]) == "best-effort") reliability = dds::Reliability::BestEffort;
        else if (std::string_view(argv[4]) != "reliable") return 2;
    }
    const std::string_view text = argc > 5 ? argv[5] : "Hello from ESP-OS DDS-XRCE";
    dds::UdpTransport transport;
    dds::UdpOptions udp;
    if (std::strchr(argv[1], ':')) udp.family = dds::AddressFamily::IPv6;
    if (!check(transport.open(udp), "UDP open")) return 1;
    dds::Endpoint agent;
    if (!check(transport.resolve(argv[1], static_cast<std::uint16_t>(port), agent), "agent resolve")) return 1;
    dds::Client client;
    dds::Config config;
    config.clientKey = key; config.mtu = mtu; config.historySlots = 8;
    config.maxSampleBytes = std::min<std::size_t>(2048, (mtu - 32) * config.historySlots - 32);
    config.maxXmlBytes = 2048;
    Received received;
    if (!check(client.configure(transport, agent, config), "configure") ||
        !check(client.setDataHandler(sample, &received), "data handler") || !check(client.connect(), "connect agent")) return 1;
    const dds::Entity participant{dds::EntityKind::Participant, 1}, topic{dds::EntityKind::Topic, 2},
        publisher{dds::EntityKind::Publisher, 3}, subscriber{dds::EntityKind::Subscriber, 4},
        writer{dds::EntityKind::DataWriter, 5}, reader{dds::EntityKind::DataReader, 6};
    constexpr auto participantXml = "<dds><participant><rtps><name>ESP-OS XRCE example</name></rtps></participant></dds>";
    constexpr auto topicXml = "<dds><topic><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></dds>";
    constexpr auto writerXml = "<dds><data_writer><topic><kind>NO_KEY</kind><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></data_writer></dds>";
    constexpr auto readerXml = "<dds><data_reader><topic><kind>NO_KEY</kind><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></data_reader></dds>";
    const char* participantProfile = std::getenv("DDS_PARTICIPANT_PROFILE");
    const auto participantResult = participantProfile && *participantProfile
        ? client.createReference(participant, {}, participantProfile, static_cast<std::uint16_t>(domain))
        : client.createXml(participant, {}, participantXml, static_cast<std::uint16_t>(domain));
    if (!check(participantResult, "create participant") ||
        !check(client.createXml(topic, participant, topicXml), "create topic") ||
        !check(client.createXml(publisher, participant, ""), "create publisher") ||
        !check(client.createXml(subscriber, participant, ""), "create subscriber") ||
        !check(client.createXml(writer, publisher, writerXml), "create writer") ||
        !check(client.createXml(reader, subscriber, readerXml), "create reader")) return 1;
    dds::ReadOptions read;
    read.reliability = reliability;
    if (!check(client.requestData(reader, read), "request data") || !check(client.poll(200), "match endpoints")) return 1;
    std::array<std::uint8_t, 2048> storage{};
    dds::CdrWriter cdr(storage);
    if (!cdr.u32(42) || !cdr.string(text) || !check(cdr.result(), "serialize sample")) return 1;
    if (!check(client.publishCdr(writer, cdr.written(), reliability), "publish")) return 1;
    for (unsigned attempt = 0; attempt < 50 && !received.valid; ++attempt)
        if (!check(client.poll(100), "receive")) return 1;
    if (!received.valid || received.index != 42 || std::string_view(received.text.data(), received.size) != text) {
        std::fprintf(stderr, "Expected sample not received through the agent\n");
        return 1;
    }
    if (!check(client.cancelData(reader), "cancel data") ||
        !check(client.deleteEntity(participant), "delete participant") || !check(client.disconnect(), "disconnect")) return 1;
    std::printf("DDS_EXAMPLE_OK stream=%s bytes=%zu index=42\n", reliability == dds::Reliability::Reliable ? "reliable" : "best-effort", text.size());
    return 0;
}
