#include "dds/Client.h"
#include <uxr/client/client.h>
#include <uxr/client/core/communication/communication.h>
#include <uxr/client/core/session/common_create_entities.h>
#include <uxr/client/util/time.h>
#include <ucdr/microcdr.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace dds {
namespace {
std::uint64_t nowMs() noexcept { return static_cast<std::uint64_t>(uxr_millis()); }
std::uint32_t remaining(std::uint64_t deadline) noexcept {
    const auto now = nowMs();
    return now >= deadline ? 0 : static_cast<std::uint32_t>(std::min<std::uint64_t>(deadline - now, 0x7fffffffu));
}
bool validReliability(Reliability value) noexcept { return value == Reliability::Reliable || value == Reliability::BestEffort; }
uxrObjectId objectId(Entity entity) noexcept { return uxr_object_id(entity.id, static_cast<std::uint8_t>(entity.kind)); }
bool parentValid(Entity entity, Entity parent) noexcept {
    if (!entity.valid()) return false;
    if (entity.kind == EntityKind::Participant) return parent.kind == EntityKind::Invalid && parent.id == 0;
    if (!parent.valid()) return false;
    if (entity.kind == EntityKind::DataWriter) return parent.kind == EntityKind::Publisher;
    if (entity.kind == EntityKind::DataReader) return parent.kind == EntityKind::Subscriber;
    return parent.kind == EntityKind::Participant;
}
bool validMode(CreationMode mode) noexcept { return mode == CreationMode::Create || mode == CreationMode::Reuse || mode == CreationMode::Replace; }
std::uint8_t creationFlags(CreationMode mode) noexcept {
    return mode == CreationMode::Reuse ? UXR_REUSE : (mode == CreationMode::Replace ? UXR_REPLACE : 0);
}
struct ActiveGuard { bool& active; explicit ActiveGuard(bool& value) noexcept : active(value) { active = true; } ~ActiveGuard() { active = false; } };
} // namespace

struct ClientImpl {
    DatagramTransport* transport{nullptr};
    Endpoint agent;
    Config config;
    grasp::Buffer rx, reliableOut, reliableIn, bestEffortOut, xmlScratch, sampleScratch;
    uxrCommunication comm{};
    uxrSession session{};
    uxrStreamId reliableOutput{}, reliableInput{}, bestEffortOutput{}, bestEffortInput{};
    DataHandler handler{nullptr};
    void* handlerContext{nullptr};
    bool active{false}, online{false};
    std::uint64_t deadline{0};
    Status ioError{Status::Ok};
    Result callbackError{};
    std::size_t delivered{0};
    std::uint16_t pendingRequest{0};
    std::uint8_t pendingStatus{UXR_STATUS_NONE};
    std::uint8_t asynchronousStatus{UXR_STATUS_NONE};

    void begin(std::uint32_t timeout) noexcept {
        deadline = nowMs() + timeout;
        ioError = Status::Ok; callbackError = {}; delivered = 0;
        pendingRequest = 0; pendingStatus = asynchronousStatus = UXR_STATUS_NONE;
    }
    Result fail(Status status, const char* message) noexcept { online = false; return Result::failure(status, message); }
    Result errors() noexcept {
        if (ioError != Status::Ok) return fail(ioError, "DDS-XRCE datagram transport failed");
        if (!callbackError) { online = false; return callbackError; }
        if (asynchronousStatus != UXR_STATUS_NONE)
            return Result::failure(Status::AgentError, "DDS agent rejected an asynchronous request", asynchronousStatus);
        return Result::success();
    }
    static std::uint8_t communicationError() noexcept { return 0; } // Per-instance errors are retained above.
    static bool send(void* context, const std::uint8_t* data, std::size_t length) noexcept {
        auto& self = *static_cast<ClientImpl*>(context);
        // A vendor flush can visit several queued fragments in one call.
        // Once any send/callback fails, do not emit later fragments as a side
        // effect of that same flush before the wrapper can return the error.
        if (self.ioError != Status::Ok || !self.callbackError) return false;
        if (length > self.config.mtu) { self.ioError = Status::MessageTooLarge; return false; }
        const auto result = self.transport->sendTo({data, length}, self.agent, remaining(self.deadline));
        if (!result || result.count != length) {
            self.ioError = result.status == Status::Ok ? Status::TransportError : result.status;
            return false;
        }
        return true;
    }
    static bool receive(void* context, std::uint8_t** data, std::size_t* length, int timeout) noexcept {
        auto& self = *static_cast<ClientImpl*>(context);
        if (self.ioError != Status::Ok || !self.callbackError) return false;
        const auto wait = timeout < 0 ? remaining(self.deadline) : std::min<std::uint32_t>(static_cast<std::uint32_t>(timeout), remaining(self.deadline));
        const auto until = nowMs() + wait;
        // A bounded loop also limits work for a flood of unrelated source ports.
        for (unsigned ignored = 0; ignored < 64; ++ignored) {
            Endpoint source;
            const auto input = self.transport->receive({self.rx.data<std::uint8_t>(), self.rx.size()}, source, remaining(until));
            if (input.status == Status::Timeout) return false;
            if (!input || input.count > self.rx.size()) {
                self.ioError = input.status == Status::Ok ? Status::TransportError : input.status;
                return false;
            }
            if (!(source == self.agent)) {
                if (nowMs() >= until) return false;
                continue;
            }
            if (input.count == 0) return false;
            *data = self.rx.data<std::uint8_t>(); *length = input.count; return true;
        }
        return false;
    }
    static void status(uxrSession*, uxrObjectId, std::uint16_t request, std::uint8_t value, void* context) noexcept {
        auto& self = *static_cast<ClientImpl*>(context);
        if (request == self.pendingRequest) self.pendingStatus = value;
        else if (value != UXR_STATUS_OK && value != UXR_STATUS_OK_MATCHED) self.asynchronousStatus = value;
    }
    static void topic(uxrSession*, uxrObjectId object, std::uint16_t request, uxrStreamId stream,
                      ucdrBuffer* buffer, std::uint16_t length, void* context) noexcept {
        auto& self = *static_cast<ClientImpl*>(context);
        if (!self.callbackError) return;
        if (object.type != UXR_DATAREADER_ID || length > self.config.maxSampleBytes || self.delivered >= self.config.maxSamplesPerOperation) {
            self.callbackError = Result::failure(Status::ResourceLimit, "DDS sample exceeds configured receive/dispatch limit");
            return;
        }
        // Reliable input may span multiple history slots. Micro CDR's on-full
        // callback advances those fragments; ub->iterator is not a contiguous
        // length-byte sample, so flatten through the actual deserializer.
        if (!ucdr_deserialize_array_uint8_t(buffer, self.sampleScratch.data<std::uint8_t>(), length)) {
            self.callbackError = Result::failure(Status::Malformed, "truncated DDS sample CDR fragments");
            return;
        }
        ++self.delivered;
        if (self.handler) {
            const SampleView sample{{EntityKind::DataReader, object.id}, request,
                stream.type == UXR_RELIABLE_STREAM ? Reliability::Reliable : Reliability::BestEffort,
                {self.sampleScratch.data<std::uint8_t>(), length}};
            self.handler(sample, self.handlerContext);
        }
    }
    bool confirmed() const noexcept {
        // Pinned upstream's uxr_is_output_up_to_date uses this exact equality.
        // There is one reliable output stream and one externally serialized owner.
        for (unsigned i = 0; i < session.streams.output_reliable_size; ++i) {
            const auto& stream = session.streams.output_reliable[i];
            if (stream.last_acknown != stream.last_sent) return false;
        }
        return true;
    }
    Result wait(std::uint16_t request, bool needStatus) noexcept {
        pendingRequest = request;
        pendingStatus = UXR_STATUS_NONE;
        uxr_flash_output_streams(&session);
        auto checked = errors();
        if (!checked) return checked;
        for (;;) {
            if (confirmed() && (!needStatus || pendingStatus != UXR_STATUS_NONE)) break;
            const auto left = remaining(deadline);
            if (!left) return fail(Status::Timeout, "DDS-XRCE reliable operation deadline expired; delivery may be unknown");
            (void)uxr_run_session_until_timeout(&session, static_cast<int>(left));
            checked = errors();
            if (!checked) return checked;
        }
        if (needStatus && pendingStatus != UXR_STATUS_OK && pendingStatus != UXR_STATUS_OK_MATCHED)
            return Result::failure(Status::AgentError, "DDS agent rejected the entity operation", pendingStatus);
        return Result::success();
    }
    std::size_t historyPayloadLimit() const noexcept { return (config.mtu - 32) * config.historySlots - 32; }
    Result create(Entity entity, Entity parent, std::string_view value, std::uint16_t domain, CreationMode mode, bool reference) noexcept {
        // Enforce the configured bound before inspecting any caller text. This
        // also keeps the scan/copy cost bounded for oversized rejected inputs.
        if (value.size() > config.maxXmlBytes || value.size() > historyPayloadLimit() - 64)
            return Result::failure(Status::ResourceLimit, "DDS XML/reference exceeds configured scratch/history capacity");
        if (!parentValid(entity, parent) || !validMode(mode) || value.find('\0') != std::string_view::npos ||
            (value.empty() && (reference || (entity.kind != EntityKind::Publisher && entity.kind != EntityKind::Subscriber))))
            return Result::failure(Status::InvalidArgument, "invalid DDS entity, parent, creation mode or string");
        if (reference && (entity.kind == EntityKind::Publisher || entity.kind == EntityKind::Subscriber))
            return Result::failure(Status::Unsupported, "publisher/subscriber profile references are not exposed by the pinned XRCE client");
        if (!value.empty()) std::memcpy(xmlScratch.data(), value.data(), value.size());
        xmlScratch.data<char>()[value.size()] = '\0';
        const auto object = objectId(entity), ancestor = objectId(parent);
        const auto flags = creationFlags(mode);
        auto* text = xmlScratch.data<char>();
        std::uint16_t request = 0;
        if (!reference) {
            switch (entity.kind) {
            case EntityKind::Participant: request = uxr_buffer_create_participant_xml(&session, reliableOutput, object, domain, text, flags); break;
            case EntityKind::Topic: request = uxr_buffer_create_topic_xml(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::Publisher: request = uxr_buffer_create_publisher_xml(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::Subscriber: request = uxr_buffer_create_subscriber_xml(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::DataWriter: request = uxr_buffer_create_datawriter_xml(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::DataReader: request = uxr_buffer_create_datareader_xml(&session, reliableOutput, object, ancestor, text, flags); break;
            default: break;
            }
        } else {
            switch (entity.kind) {
            case EntityKind::Participant: request = uxr_buffer_create_participant_ref(&session, reliableOutput, object, domain, text, flags); break;
            case EntityKind::Topic: request = uxr_buffer_create_topic_ref(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::DataWriter: request = uxr_buffer_create_datawriter_ref(&session, reliableOutput, object, ancestor, text, flags); break;
            case EntityKind::DataReader: request = uxr_buffer_create_datareader_ref(&session, reliableOutput, object, ancestor, text, flags); break;
            default: break;
            }
        }
        if (!request) return fail(Status::ResourceLimit, "DDS entity request could not fit the reliable history");
        return wait(request, true);
    }
};

Client::Client() noexcept : impl_(grasp::makeUnique<ClientImpl>(grasp::Placement::Internal)) {}
Client::~Client() noexcept = default;
bool Client::configured() const noexcept { return impl_ && impl_->transport; }
bool Client::connected() const noexcept { return impl_ && impl_->online; }
void Client::reset() noexcept {
    if (!impl_ || impl_->active) return;
    impl_->online = false; impl_->transport = nullptr;
    impl_->rx.reset(); impl_->reliableOut.reset(); impl_->reliableIn.reset(); impl_->bestEffortOut.reset();
    impl_->xmlScratch.reset(); impl_->sampleScratch.reset();
    impl_->session = {}; impl_->comm = {};
}
Result Client::configure(DatagramTransport& transport, const Endpoint& agent, const Config& config) noexcept {
    if (!impl_) return Result::failure(Status::NoMemory, "DDS client control allocation failed");
    if (impl_->active || impl_->online) return Result::failure(Status::Busy, "reset/disconnect DDS client before reconfiguration");
    if (!agent.valid() || agent.multicast() || !config.clientKey || config.mtu < 128 || config.mtu > 1024 ||
        config.historySlots < 2 || config.historySlots > 32 || (config.historySlots & (config.historySlots - 1)) ||
        !config.maxSampleBytes || config.maxSampleBytes > 65535 ||
        config.maxSampleBytes > (config.mtu - 32) * config.historySlots - 32 ||
        config.maxXmlBytes > 65535 || !config.rpcTimeoutMs || config.rpcTimeoutMs > 60000 ||
        !config.sessionAttempts || config.sessionAttempts > 10 || !config.maxSamplesPerOperation || config.maxSamplesPerOperation > 4096)
        return Result::failure(Status::InvalidArgument, "invalid DDS client endpoint, key or resource bounds");
    grasp::Buffer rx(config.mtu, grasp::Placement::Internal), best(config.mtu, config.historyPlacement),
        out(config.mtu * config.historySlots, config.historyPlacement), in(config.mtu * config.historySlots, config.historyPlacement),
        xml(config.maxXmlBytes + 1, config.historyPlacement), sample(config.maxSampleBytes, config.historyPlacement);
    if (!rx.data() || !best.data() || !out.data() || !in.data() || !xml.data() || !sample.data())
        return Result::failure(Status::NoMemory, "DDS transport/history/scratch buffer allocation failed");
    // Micro CDR advances over alignment padding rather than filling it. Clear
    // owned storage before handing it to the vendor so the first outbound
    // datagrams cannot expose bytes left by unrelated previous heap owners.
    // This is configuration-time work; message processing still allocates none.
    for (auto* buffer : {&rx, &best, &out, &in, &xml, &sample})
        std::memset(buffer->data(), 0, buffer->size());
    auto& state = *impl_;
    state.rx = std::move(rx); state.bestEffortOut = std::move(best); state.reliableOut = std::move(out);
    state.reliableIn = std::move(in); state.xmlScratch = std::move(xml); state.sampleScratch = std::move(sample);
    state.transport = &transport; state.agent = agent; state.config = config;
    state.comm = {&state, ClientImpl::send, ClientImpl::receive, ClientImpl::communicationError, static_cast<std::uint16_t>(config.mtu)};
    return Result::success();
}
Result Client::setDataHandler(DataHandler handler, void* context) noexcept {
    if (!impl_) return Result::failure(Status::NoMemory, "DDS client control allocation failed");
    if (impl_->active) return Result::failure(Status::Busy, "DDS callback cannot mutate an active client");
    impl_->handler = handler; impl_->handlerContext = context; return Result::success();
}
Result Client::connect() noexcept {
    if (!configured()) return Result::failure(impl_ ? Status::NotReady : Status::NoMemory, "DDS client is not configured");
    auto& state = *impl_;
    if (state.active || state.online) return Result::failure(Status::Busy, "DDS client already active/connected");
    ActiveGuard guard(state.active); state.begin(state.config.rpcTimeoutMs);
    uxr_init_session(&state.session, &state.comm, state.config.clientKey);
    uxr_set_topic_callback(&state.session, ClientImpl::topic, &state);
    uxr_set_status_callback(&state.session, ClientImpl::status, &state);
    for (std::size_t attempt = 0; attempt < state.config.sessionAttempts && remaining(state.deadline); ++attempt) {
        // With zero retries upstream sends CREATE_CLIENT without waiting. Its
        // false return only means no STATUS_AGENT has been received yet.
        (void)uxr_create_session_retries(&state.session, 0);
        auto checked = state.errors(); if (!checked) return checked;
        const auto retryDeadline = std::min(state.deadline, nowMs() + 1000);
        while (remaining(retryDeadline) && state.session.info.last_requested_status == UXR_STATUS_NONE) {
            (void)uxr_run_session_until_timeout(&state.session, static_cast<int>(remaining(retryDeadline)));
            checked = state.errors(); if (!checked) return checked;
        }
        if (state.session.info.last_requested_status != UXR_STATUS_NONE) {
            if (state.session.info.last_requested_status != UXR_STATUS_OK)
                return Result::failure(Status::AgentError, "DDS agent refused the session", state.session.info.last_requested_status);
            state.reliableOutput = uxr_create_output_reliable_stream(&state.session, state.reliableOut.data<std::uint8_t>(), state.reliableOut.size(), static_cast<std::uint16_t>(state.config.historySlots));
            state.reliableInput = uxr_create_input_reliable_stream(&state.session, state.reliableIn.data<std::uint8_t>(), state.reliableIn.size(), static_cast<std::uint16_t>(state.config.historySlots));
            state.bestEffortOutput = uxr_create_output_best_effort_stream(&state.session, state.bestEffortOut.data<std::uint8_t>(), state.bestEffortOut.size());
            state.bestEffortInput = uxr_create_input_best_effort_stream(&state.session);
            if (state.reliableOutput.type != UXR_RELIABLE_STREAM || state.reliableInput.type != UXR_RELIABLE_STREAM ||
                state.bestEffortOutput.type != UXR_BEST_EFFORT_STREAM || state.bestEffortInput.type != UXR_BEST_EFFORT_STREAM)
                return state.fail(Status::ResourceLimit, "DDS configured stream slots are unavailable");
            state.online = true; return Result::success();
        }
    }
    return state.fail(Status::Timeout, "DDS agent session handshake timed out");
}
Result Client::disconnect() noexcept {
    if (!impl_) return Result::failure(Status::NoMemory, "DDS client control allocation failed");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (!impl_->online) return Result::success();
    auto& state = *impl_; ActiveGuard guard(state.active); state.begin(state.config.rpcTimeoutMs);
    (void)uxr_delete_session_retries(&state.session, 0);
    auto checked = state.errors();
    while (checked && remaining(state.deadline) && state.session.info.last_requested_status == UXR_STATUS_NONE) {
        (void)uxr_run_session_until_timeout(&state.session, static_cast<int>(remaining(state.deadline)));
        checked = state.errors();
    }
    state.online = false;
    if (!checked) return checked;
    if (state.session.info.last_requested_status == UXR_STATUS_NONE) return Result::failure(Status::Timeout, "DDS session deletion timed out");
    return state.session.info.last_requested_status == UXR_STATUS_OK ? Result::success() :
        Result::failure(Status::AgentError, "DDS agent rejected session deletion", state.session.info.last_requested_status);
}
Result Client::createXml(Entity entity, Entity parent, std::string_view xml, std::uint16_t domain, CreationMode mode) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    return impl_->create(entity, parent, xml, domain, mode, false);
}
Result Client::createReference(Entity entity, Entity parent, std::string_view reference, std::uint16_t domain, CreationMode mode) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    return impl_->create(entity, parent, reference, domain, mode, true);
}
Result Client::deleteEntity(Entity entity) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (!entity.valid()) return Result::failure(Status::InvalidArgument, "invalid DDS entity");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    const auto request = uxr_buffer_delete_entity(&impl_->session, impl_->reliableOutput, objectId(entity));
    if (!request) return impl_->fail(Status::ResourceLimit, "DDS delete request does not fit history");
    return impl_->wait(request, true);
}
Result Client::publishCdr(Entity writer, Bytes data, Reliability reliability) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (!writer.valid() || writer.kind != EntityKind::DataWriter || !validReliability(reliability))
        return Result::failure(Status::InvalidArgument, "DDS publish needs a DataWriter and valid reliability");
    if (data.size() > impl_->config.maxSampleBytes ||
        (reliability == Reliability::BestEffort && data.size() > impl_->config.mtu - 32))
        return Result::failure(Status::ResourceLimit, "DDS sample exceeds configured/stream capacity");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    const auto stream = reliability == Reliability::Reliable ? impl_->reliableOutput : impl_->bestEffortOutput;
    const auto request = uxr_buffer_topic(&impl_->session, stream, objectId(writer), const_cast<std::uint8_t*>(data.data()), data.size());
    if (!request) return impl_->fail(Status::ResourceLimit, "DDS sample does not fit available stream history");
    if (reliability == Reliability::Reliable) return impl_->wait(request, false);
    uxr_flash_output_streams(&impl_->session);
    return impl_->errors();
}
Result Client::requestData(Entity reader, const ReadOptions& options) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (!reader.valid() || reader.kind != EntityKind::DataReader || !validReliability(options.reliability))
        return Result::failure(Status::InvalidArgument, "DDS read needs a DataReader and valid reliability");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    const uxrDeliveryControl control{options.maxSamples, options.maxElapsedSeconds, options.maxBytesPerSecond, options.minPacePeriodMs};
    const auto input = options.reliability == Reliability::Reliable ? impl_->reliableInput : impl_->bestEffortInput;
    const auto request = uxr_buffer_request_data(&impl_->session, impl_->reliableOutput, objectId(reader), input, &control);
    if (!request) return impl_->fail(Status::ResourceLimit, "DDS read request does not fit stream history");
    return impl_->wait(request, false);
}
Result Client::cancelData(Entity reader) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (!reader.valid() || reader.kind != EntityKind::DataReader) return Result::failure(Status::InvalidArgument, "DDS cancel needs a DataReader");
    ActiveGuard guard(impl_->active); impl_->begin(impl_->config.rpcTimeoutMs);
    const auto request = uxr_buffer_cancel_data(&impl_->session, impl_->reliableOutput, objectId(reader));
    if (!request) return impl_->fail(Status::ResourceLimit, "DDS cancel request does not fit stream history");
    return impl_->wait(request, false);
}
Result Client::poll(std::uint32_t timeoutMs) noexcept {
    if (!connected()) return Result::failure(Status::NotReady, "DDS session is not connected");
    if (impl_->active) return Result::failure(Status::Busy, "DDS operation/callback already active");
    if (timeoutMs > 60000) return Result::failure(Status::InvalidArgument, "DDS poll timeout exceeds one minute");
    ActiveGuard guard(impl_->active); impl_->begin(timeoutMs);
    do {
        (void)uxr_run_session_until_timeout(&impl_->session, static_cast<int>(remaining(impl_->deadline)));
        const auto checked = impl_->errors(); if (!checked) return checked;
    } while (remaining(impl_->deadline));
    return Result::success();
}
} // namespace dds
