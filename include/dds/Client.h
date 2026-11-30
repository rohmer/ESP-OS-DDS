#pragma once
#include "Types.h"
#include "Transport.h"
#include <Grasp.h>

namespace dds {
struct Config {
    std::uint32_t clientKey{0}; // Required: nonzero, unique among active agent clients.
    std::size_t mtu{1024}; // 128..1024 bytes; total history slot size.
    std::size_t historySlots{4}; // Power of two, 2..32, per reliable direction.
    std::size_t maxSampleBytes{2048};
    std::size_t maxXmlBytes{2048};
    std::uint32_t rpcTimeoutMs{3000};
    std::size_t sessionAttempts{3}; // 1..10; retry interval 1 second, bounded by rpcTimeoutMs.
    std::size_t maxSamplesPerOperation{64};
    grasp::Placement historyPlacement{grasp::Placement::PreferExternal};
};
struct ReadOptions {
    Reliability reliability{Reliability::Reliable};
    std::uint16_t maxSamples{0xffff}; // 0xffff = unlimited.
    std::uint16_t maxElapsedSeconds{0}; // Zero = unlimited.
    std::uint16_t maxBytesPerSecond{0}; // Zero = unlimited.
    std::uint16_t minPacePeriodMs{0};
};
struct SampleView {
    Entity reader;
    std::uint16_t requestId{0};
    Reliability reliability{Reliability::BestEffort};
    Bytes cdr;
};
// Called synchronously from any operation servicing the session. Bytes borrow
// preallocated sample scratch (flattened across fragments) until callback return.
// The callback must finish promptly and must not reenter this Client.
using DataHandler = void (*)(const SampleView& sample, void* context) noexcept;
struct ClientImpl;

// DDS-XRCE client, via an external DDS agent. One owner serializes all calls.
// Owns Grasp buffers, borrows an already-open datagram transport. No background
// task, discovery service, automatic reconnect or application sample replay.
class Client {
    grasp::UniquePtr<ClientImpl> impl_;
public:
    Client() noexcept;
    ~Client() noexcept;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    [[nodiscard]] Result configure(DatagramTransport& transport, const Endpoint& agent, const Config& config) noexcept;
    [[nodiscard]] Result connect() noexcept;
    [[nodiscard]] Result disconnect() noexcept;
    void reset() noexcept; // Immediate local teardown; never closes borrowed transport.
    [[nodiscard]] bool configured() const noexcept;
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] Result setDataHandler(DataHandler handler, void* context = nullptr) noexcept;
    // XML/reference strings are copied into bounded scratch and are not retained.
    // Participant parent is {}, with explicit DDS domain. Other parent kinds:
    // Topic/Publisher/Subscriber -> Participant, Writer -> Publisher, Reader -> Subscriber.
    [[nodiscard]] Result createXml(Entity entity, Entity parent, std::string_view xml,
        std::uint16_t domain = 0, CreationMode mode = CreationMode::Replace) noexcept;
    // Reference creation is supported for Participant/Topic/DataWriter/DataReader.
    // Publisher/Subscriber use createXml with an empty string for default QoS.
    [[nodiscard]] Result createReference(Entity entity, Entity parent, std::string_view reference,
        std::uint16_t domain = 0, CreationMode mode = CreationMode::Replace) noexcept;
    [[nodiscard]] Result deleteEntity(Entity entity) noexcept;
    // Serialized sample starts at CDR offset zero, without a DDS encapsulation
    // header. Reliable success means XRCE agent stream acknowledgment, not an
    // end-to-end subscriber/application acknowledgment.
    [[nodiscard]] Result publishCdr(Entity writer, Bytes cdr, Reliability reliability = Reliability::Reliable) noexcept;
    // Confirms delivery of the control request; it does not wait for a sample.
    // Agent rejection can also arrive asynchronously and is surfaced by poll/RPC.
    [[nodiscard]] Result requestData(Entity reader, const ReadOptions& options = {}) noexcept;
    [[nodiscard]] Result cancelData(Entity reader) noexcept;
    // Services incoming data and reliable stream heartbeats/ACKs for this time.
    // Empty healthy polls succeed. An I/O failure or unresolved reliable timeout
    // invalidates the session; reconnect/recreate explicitly before more work.
    [[nodiscard]] Result poll(std::uint32_t timeoutMs = 0) noexcept;
};
} // namespace dds
