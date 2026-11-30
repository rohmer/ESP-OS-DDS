#include <Dds.h>
#include <dds/UdpTransport.h>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <nvs_flash.h>
#include <protocol_examples_common.h>
#include <sdkconfig.h>
#include <string_view>

namespace {
constexpr const char* tag = "dds_example";
bool check(dds::Result result, const char* operation) {
    if (result) return true;
    ESP_LOGE(tag, "%s failed: %s (status=%u agent=0x%02x)", operation, result.message,
        static_cast<unsigned>(result.status), static_cast<unsigned>(result.agentStatus));
    return false;
}
struct Received {
    bool valid{false};
    std::uint32_t index{0};
    std::array<char, 128> message{};
    std::size_t length{0};
    std::string_view expected;
};
void onSample(const dds::SampleView& data, void* context) noexcept {
    auto& output = *static_cast<Received*>(context);
    if (data.reader != dds::Entity{dds::EntityKind::DataReader, 6}) return;
    dds::CdrReader cdr(data.cdr, dds::Endianness::Little);
    std::uint32_t index = 0;
    std::string_view text;
    if (!cdr.u32(index) || !cdr.string(text, output.message.size()) || !cdr.finish() ||
        index != 42 || text != output.expected || text.size() > output.message.size()) return;
    // SampleView and its CDR strings borrow reusable client scratch. Retain a
    // copy before returning; no client call is made from this callback.
    if (!text.empty()) std::memcpy(output.message.data(), text.data(), text.size());
    output.index = index; output.length = text.size(); output.valid = true;
}
struct SessionGuard {
    dds::Client& client;
    ~SessionGuard() {
        if (client.connected()) (void)check(client.disconnect(), "cleanup session");
    }
};

bool runDemo() {
    dds::UdpTransport transport; // Must outlive the client borrowing it.
    dds::UdpOptions udp;
    if (std::string_view(CONFIG_DDS_EXAMPLE_HOST).find(':') != std::string_view::npos)
        udp.family = dds::AddressFamily::IPv6;
    if (!check(transport.open(udp), "UDP open")) return false;
    dds::Endpoint agent;
    if (!check(transport.resolve(CONFIG_DDS_EXAMPLE_HOST, CONFIG_DDS_EXAMPLE_PORT, agent), "resolve agent")) return false;

    std::array<char, 96> expected{};
    const auto length = std::snprintf(expected.data(), expected.size(),
        "Hello from ESP-OS DDS-XRCE key=%08" PRIx32, static_cast<std::uint32_t>(CONFIG_DDS_EXAMPLE_CLIENT_KEY));
    if (length < 0 || static_cast<std::size_t>(length) >= expected.size()) return false;
    Received received;
    received.expected = std::string_view(expected.data(), static_cast<std::size_t>(length));
    dds::Client client;
    dds::Config config;
    config.clientKey = CONFIG_DDS_EXAMPLE_CLIENT_KEY;
    config.mtu = 512; config.historySlots = 8;
    config.maxSampleBytes = 256; config.maxXmlBytes = 1024;
    if (!check(client.configure(transport, agent, config), "configure") ||
        !check(client.setDataHandler(onSample, &received), "set handler") ||
        !check(client.connect(), "connect agent")) return false;
    SessionGuard cleanup{client};

    const dds::Entity participant{dds::EntityKind::Participant, 1}, topic{dds::EntityKind::Topic, 2},
        publisher{dds::EntityKind::Publisher, 3}, subscriber{dds::EntityKind::Subscriber, 4},
        writer{dds::EntityKind::DataWriter, 5}, reader{dds::EntityKind::DataReader, 6};
    constexpr auto participantXml = "<dds><participant><rtps><name>ESP-OS ESP32 XRCE example</name></rtps></participant></dds>";
    constexpr auto topicXml = "<dds><topic><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></dds>";
    constexpr auto writerXml = "<dds><data_writer><topic><kind>NO_KEY</kind><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></data_writer></dds>";
    constexpr auto readerXml = "<dds><data_reader><topic><kind>NO_KEY</kind><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></data_reader></dds>";
    const auto profile = std::string_view(CONFIG_DDS_EXAMPLE_PARTICIPANT_PROFILE);
    const auto participantResult = profile.empty()
        ? client.createXml(participant, {}, participantXml, CONFIG_DDS_EXAMPLE_DOMAIN)
        : client.createReference(participant, {}, profile, CONFIG_DDS_EXAMPLE_DOMAIN);
    if (!check(participantResult, "create participant") ||
        !check(client.createXml(topic, participant, topicXml), "create topic") ||
        !check(client.createXml(publisher, participant, ""), "create publisher") ||
        !check(client.createXml(subscriber, participant, ""), "create subscriber") ||
        !check(client.createXml(writer, publisher, writerXml), "create writer") ||
        !check(client.createXml(reader, subscriber, readerXml), "create reader")) return false;

#if CONFIG_DDS_EXAMPLE_RELIABLE
    constexpr auto reliability = dds::Reliability::Reliable;
#else
    constexpr auto reliability = dds::Reliability::BestEffort;
#endif
    dds::ReadOptions read;
    read.reliability = reliability;
    if (!check(client.requestData(reader, read), "request data") ||
        !check(client.poll(200), "match endpoints")) return false;
    std::array<std::uint8_t, 256> sample{};
    dds::CdrWriter cdr(sample, dds::Endianness::Little);
    if (!cdr.u32(42) || !cdr.string(received.expected) || !check(cdr.result(), "encode CDR")) return false;
    if (!check(client.publishCdr(writer, cdr.written(), reliability), "publish")) return false;
    const auto until = esp_timer_get_time() + std::int64_t{5000000};
    while (!received.valid && esp_timer_get_time() < until)
        if (!check(client.poll(100), "receive sample")) return false;
    if (!received.valid) { ESP_LOGE(tag, "Expected counter sample was not received through the agent"); return false; }
    if (!check(client.cancelData(reader), "cancel data") ||
        !check(client.deleteEntity(participant), "delete participant") ||
        !check(client.disconnect(), "disconnect agent")) return false;
    ESP_LOGI(tag, "DDS_ESP_EXAMPLE_OK stream=%s index=%" PRIu32 " bytes=%u",
        reliability == dds::Reliability::Reliable ? "reliable" : "best-effort", received.index,
        static_cast<unsigned>(received.length));
    return true;
}
} // namespace

extern "C" void app_main() {
    if (std::string_view(CONFIG_DDS_EXAMPLE_HOST) == "agent.example.invalid" || CONFIG_DDS_EXAMPLE_CLIENT_KEY == 0) {
        ESP_LOGE(tag, "Configure the agent address and unique nonzero client key in menuconfig -> DDS-XRCE example");
        return;
    }
    // Keep persistent application data on initialization errors: no NVS erase.
    auto result = nvs_flash_init();
    if (result == ESP_OK) result = esp_netif_init();
    if (result == ESP_OK) result = esp_event_loop_create_default();
    if (result == ESP_OK) result = example_connect();
    if (result != ESP_OK) { ESP_LOGE(tag, "Network initialization failed: %s", esp_err_to_name(result)); return; }
    (void)runDemo();
    result = example_disconnect();
    if (result != ESP_OK) ESP_LOGW(tag, "Network teardown: %s", esp_err_to_name(result));
}
