#include <Dds.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <thread>
#include <vector>

namespace {
unsigned checks = 0;
void check(bool value, int line) { ++checks; if (!value) { std::fprintf(stderr, "DDS_SESSION_FAILED line=%d\n", line); std::exit(1); } }
dds::Endpoint endpoint() { dds::Endpoint result; result.address[0] = 127; result.address[3] = 1; result.port = 8888; return result; }
class Agent final : public dds::DatagramTransport {
public:
    std::deque<std::vector<std::uint8_t>> responses;
    std::vector<std::vector<std::uint8_t>> sent;
    bool rejectSession{false}, rejectEntity{false}, transportFail{false}, partialSend{false}, silent{false};
    unsigned userPublishes{0};
    std::uint16_t inboundSequence{0};
    dds::IoResult sendTo(dds::Bytes data, const dds::Endpoint&, std::uint32_t) noexcept override {
        sent.emplace_back(data.begin(), data.end());
        if (transportFail) return {dds::Status::TransportError, 0};
        if (partialSend) return {dds::Status::Ok, data.size() - 1};
        if (silent) return {dds::Status::Ok, data.size()};
        const auto header = data[0] >= 0x80 ? 4u : 8u;
        if (data.size() < header + 4) return {dds::Status::Ok, data.size()};
        const auto kind = data[header];
        if (kind == 0) {
            responses.push_back({0x81,0,0,0,4,1,11,0,static_cast<std::uint8_t>(rejectSession ? 0x83 : 0),0,0x58,0x52,0x43,0x45,1,0,1,15,0});
        } else {
            if (data[1] == 0x80) {
                const auto next = static_cast<std::uint16_t>((static_cast<unsigned>(data[2]) | (static_cast<unsigned>(data[3]) << 8)) + 1);
                responses.push_back({0x81,0,0,0,10,1,5,0,static_cast<std::uint8_t>(next),static_cast<std::uint8_t>(next >> 8),0,0,0x80});
            }
            if ((kind == 1 || kind == 3) && data.size() >= header + 8) {
                const auto sequence = data[1] == 0 ? 0 : inboundSequence++;
                std::vector<std::uint8_t> status{0x81,static_cast<std::uint8_t>(data[1] == 0 ? 0 : 1),static_cast<std::uint8_t>(sequence),static_cast<std::uint8_t>(sequence >> 8),5,1,6,0};
                status.insert(status.end(), data.begin() + header + 4, data.begin() + header + 8);
                status.push_back(rejectEntity ? 0x84 : 0); status.push_back(0); responses.push_back(std::move(status));
            }
            if (kind == 7) ++userPublishes;
            if (kind == 8 && data.size() >= header + 8) {
                const std::array<std::uint8_t, 8> sample{42,0,0,0,17,0,0,0};
                const auto sequence = inboundSequence++;
                std::vector<std::uint8_t> topic{0x81,1,static_cast<std::uint8_t>(sequence),static_cast<std::uint8_t>(sequence >> 8),9,1,12,0};
                topic.insert(topic.end(), data.begin() + header + 4, data.begin() + header + 8);
                topic.insert(topic.end(), sample.begin(), sample.end()); responses.push_back(std::move(topic));
            }
        }
        return {dds::Status::Ok, data.size()};
    }
    dds::IoResult receive(dds::MutableBytes buffer, dds::Endpoint& source, std::uint32_t timeout) noexcept override {
        if (transportFail) return {dds::Status::TransportError, 0};
        if (responses.empty()) {
            if (timeout) std::this_thread::sleep_for(std::chrono::milliseconds(std::min<std::uint32_t>(timeout, 10)));
            return {dds::Status::Timeout, 0};
        }
        auto packet = std::move(responses.front()); responses.pop_front();
        if (packet.size() > buffer.size()) return {dds::Status::MessageTooLarge, 0};
        std::copy(packet.begin(), packet.end(), buffer.begin()); source = endpoint(); return {dds::Status::Ok, packet.size()};
    }
};
struct Capture { dds::Client* client; unsigned calls{0}; bool reentrantBusy{false}; std::vector<std::uint8_t> bytes; };
void sample(const dds::SampleView& value, void* pointer) noexcept {
    auto& capture = *static_cast<Capture*>(pointer);
    ++capture.calls; capture.bytes.assign(value.cdr.begin(), value.cdr.end());
    capture.reentrantBusy = capture.client->poll(0).status == dds::Status::Busy;
}
}
#define CHECK(value) check(bool(value), __LINE__)
int main() {
    dds::Config config; config.clientKey = 0x88776655; config.rpcTimeoutMs = 50;
    const dds::Entity participant{dds::EntityKind::Participant,1}, topic{dds::EntityKind::Topic,1}, publisher{dds::EntityKind::Publisher,1},
        subscriber{dds::EntityKind::Subscriber,1}, writer{dds::EntityKind::DataWriter,1}, reader{dds::EntityKind::DataReader,1};
    {
        Agent agent; dds::Client client;
        CHECK(!client.configured() && !client.connected()); CHECK(client.poll().status == dds::Status::NotReady);
        CHECK(client.configure(agent, endpoint(), config)); CHECK(client.configured()); CHECK(client.connect()); CHECK(client.connected());
        CHECK(client.createXml(participant, {}, "<participant/>")); CHECK(client.createXml(topic, participant, "<topic/>"));
        CHECK(client.createXml(publisher, participant, "")); CHECK(client.createXml(subscriber, participant, ""));
        CHECK(client.createXml(writer, publisher, "<writer/>")); CHECK(client.createXml(reader, subscriber, "<reader/>"));
        CHECK(client.createReference(publisher, participant, "unsupported").status == dds::Status::Unsupported);
        CHECK(client.createXml(writer, participant, "badparent").status == dds::Status::InvalidArgument);
        CHECK(client.createXml(topic, participant, std::string_view("a\0b",3)).status == dds::Status::InvalidArgument);
        const std::array<char, 2049> oversized{};
        const auto beforeOversize = agent.sent.size();
        CHECK(client.createXml(topic, participant, {oversized.data(), oversized.size()}).status == dds::Status::ResourceLimit);
        CHECK(client.createReference(topic, participant, {oversized.data(), oversized.size()}).status == dds::Status::ResourceLimit);
        CHECK(agent.sent.size() == beforeOversize && client.connected());
        agent.rejectEntity = true; const auto error = client.createReference(topic, participant, "unknown");
        CHECK(error.status == dds::Status::AgentError && error.agentStatus == 0x84); CHECK(client.connected()); agent.rejectEntity = false;
        const std::array<std::uint8_t, 8> data{1,0,0,0,2,0,0,0};
        CHECK(client.publishCdr(writer, data)); CHECK(client.publishCdr(writer, data, dds::Reliability::BestEffort)); CHECK(agent.userPublishes == 2);
        CHECK(client.publishCdr(reader, data).status == dds::Status::InvalidArgument);
        Capture capture{}; capture.client = &client; CHECK(client.setDataHandler(sample, &capture)); CHECK(client.requestData(reader));
        CHECK(client.poll(0)); CHECK(capture.calls == 1 && capture.reentrantBusy);
        CHECK(capture.bytes == std::vector<std::uint8_t>({42,0,0,0,17,0,0,0}));
        CHECK(client.deleteEntity(writer)); CHECK(client.disconnect()); CHECK(!client.connected() && client.configured());
        client.reset(); CHECK(!client.configured());
    }
    {
        Agent agent; agent.rejectSession = true; dds::Client client; CHECK(client.configure(agent, endpoint(), config));
        const auto refused = client.connect(); CHECK(refused.status == dds::Status::AgentError && refused.agentStatus == 0x83); CHECK(!client.connected());
    }
    {
        Agent agent; agent.transportFail = true; dds::Client client; CHECK(client.configure(agent, endpoint(), config));
        const auto start = std::chrono::steady_clock::now(); CHECK(client.connect().status == dds::Status::TransportError);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200)); CHECK(!client.connected());
    }
    {
        Agent agent; agent.partialSend = true; dds::Client client; CHECK(client.configure(agent, endpoint(), config));
        CHECK(client.connect().status == dds::Status::TransportError); CHECK(!client.connected());
    }
    {
        Agent agent; agent.silent = true; dds::Client client; CHECK(client.configure(agent, endpoint(), config));
        const auto start = std::chrono::steady_clock::now(); CHECK(client.connect().status == dds::Status::Timeout);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(250)); CHECK(!client.connected());
    }
    {
        Agent agent; dds::Client client; auto fragmented = config;
        fragmented.mtu = 256; fragmented.historySlots = 8; fragmented.maxSampleBytes = 1024;
        CHECK(client.configure(agent, endpoint(), fragmented)); CHECK(client.connect());
        const auto before = agent.sent.size();
        agent.transportFail = true;
        const std::array<std::uint8_t, 900> payload{};
        CHECK(client.publishCdr(writer, payload).status == dds::Status::TransportError);
        CHECK(agent.sent.size() == before + 1); // Later fragments never reach the transport.
        CHECK(!client.connected());
    }
    for (unsigned invalid = 0; invalid < 8; ++invalid) {
        Agent agent; dds::Client client; auto bad = config;
        if (invalid == 0) bad.clientKey = 0;
        if (invalid == 1) bad.mtu = 127;
        if (invalid == 2) bad.mtu = 1025;
        if (invalid == 3) bad.historySlots = 3;
        if (invalid == 4) bad.historySlots = 64;
        if (invalid == 5) bad.maxSampleBytes = 65536;
        if (invalid == 6) bad.rpcTimeoutMs = 0;
        if (invalid == 7) bad.sessionAttempts = 0;
        CHECK(client.configure(agent, endpoint(), bad).status == dds::Status::InvalidArgument); CHECK(!client.configured()); CHECK(agent.sent.empty());
    }
    for (unsigned cycle = 0; cycle < 32; ++cycle) {
        Agent agent; dds::Client client; CHECK(client.configure(agent, endpoint(), config)); CHECK(client.connect()); CHECK(client.createXml(participant, {}, "participant")); CHECK(client.disconnect()); client.reset(); CHECK(!client.configured());
    }
    std::printf("DDS_SESSION_OK checks=%u ownership_cycles=32\n", checks);
}
