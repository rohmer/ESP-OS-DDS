# DDS-XRCE client

The [`dds` component](../README.md) connects ESP-OS applications
to DDS through an **external DDS-XRCE agent**. It provides an ESP-OS C++20
wrapper and bounded CDR serialization helpers around pinned Micro XRCE-DDS
Client 3.0.1 and Micro CDR 2.0.2 sources. It does not implement standalone
RTPS participant discovery or replace a DDS agent. See the
[source manifest](../UPSTREAM.json) for commits and file hashes.

## Add to a project

In Project Creator select **Libraries → DDS-XRCE**, then **Generate** or
**Regenerate project**. Grasp is selected automatically. The checkbox is saved
with the other settings and appears in the YAML preview/project metadata. Wi-Fi
is independent; the application owns network and service startup.

```yaml
libraries:
  dds: true
```

The CLI supports `--dds`, `--no-dds`, and `--show-libraries`. Omitted DDS settings
default to false. Unmodified generated application CMake files are upgraded
safely on regeneration; custom application wiring is preserved and may need an
explicit `dds` requirement. A custom dependency can retain a library even when
its checkbox is off.

ESP-IDF component:

```cmake
idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "." REQUIRES dds)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
```

Native host:

```cmake
add_subdirectory(path/to/ESPOS/components/dds dds)
target_link_libraries(my_application PRIVATE dds::dds)
```

The component links Grasp, a C99 XRCE/CDR core, and C++20 wrapper/transport/time
code. ESP-IDF adds lwIP and SDK timers; native UDP uses Winsock or POSIX sockets.
Neither CoAP nor AMQP is a dependency. The fixed profile enables one input and
output stream of each reliability kind. Discovery, built-in vendor transports,
serial framing, shared-memory/matching, multithreading and nonstandard large
writes are disabled. Local `include/uxr/client/config.h` and `include/ucdr/config.h`
provide the profile; vendor snapshots are not modified.

## Connect to an agent

Initialize the platform network first. On a host, the OS network is already
available; an ESP-IDF application must initialize its selected interface.

```cpp
#include <Dds.h>
#include <dds/UdpTransport.h>

dds::UdpTransport transport; // Must outlive Client.
auto result = transport.open(); // IPv4, ephemeral local UDP source port.
if (!result) return;
dds::Endpoint agent;
result = transport.resolve("192.0.2.10", 8888, agent); // Replace with your agent.
if (!result) return;
dds::Config config;
config.clientKey = 0x45535001; // Required, nonzero, unique for each active client.
dds::Client client;
result = client.configure(transport, agent, config);
if (!result) return;
result = client.connect();
if (!result) return;
```

Use an agent compatible with the included 3.x client. The validation suite used
Micro XRCE-DDS Agent 3.0.2 backed by Fast DDS 3.3. The agent is a separate PC or
server process, not firmware linked into the ESP32. A client key identifies a
session; it is not a password or authentication credential. Active clients
sharing an agent must use distinct keys.

`configure` allocates all wrapper-owned control/history/scratch storage before
network I/O. It borrows the transport and rejects invalid bounds. `connect`
sends CREATE_CLIENT and waits for the agent's session status with bounded
retries. `connected()` reports local state, not background proof of agent
liveness. Empty healthy polls succeed; transport errors and unresolved reliable
operations expose loss when the session is serviced. No automatic agent
discovery, ping thread, reconnect, topology restoration or sample replay runs.

## Create DDS entities

An `Entity` combines a kind with a nonzero 12-bit ID (1–4095). Supported kinds
and parent relationships are:

| Kind | Parent |
| --- | --- |
| Participant | `{}`; pass the DDS domain separately |
| Topic, Publisher, Subscriber | Participant |
| DataWriter | Publisher |
| DataReader | Subscriber |

```cpp
const dds::Entity participant{dds::EntityKind::Participant, 1};
const dds::Entity topic{dds::EntityKind::Topic, 2};
result = client.createXml(participant, {},
    "<dds><participant><rtps><name>sensor</name></rtps></participant></dds>", 0);
if (!result) return;
result = client.createXml(topic, participant,
    "<dds><topic><name>ESPOS_Counter</name><dataType>ESPOS_Counter</dataType></topic></dds>");
if (!result) return;
```

`createXml` passes entity XML to the agent. Empty XML is allowed for the
Publisher/Subscriber default containers. `CreationMode::Replace` is the
default; `Create` and `Reuse` are also available. The agent validates XML,
references and DDS QoS; a rejection returns `Status::AgentError` with
`Result::agentStatus`. OK and OK_MATCHED statuses count as success. XML/profile
strings are copied into bounded scratch for the operation and not retained.

`createReference(entity, parent, profileName, domain, mode)` uses a profile
already loaded at the agent. Participant, Topic, DataWriter and DataReader
references are supported; Publisher/Subscriber references return `Unsupported`
because this pinned client exposes no such operation. `deleteEntity` sends a
bounded deletion request. Choose IDs deliberately and recreate the topology
after reconnecting. The [complete native example](../examples/native/main.cpp)
creates all six entities and deletes its participant after use.

An entity's DDS topic/type/QoS must match other DDS participants. XRCE stream
reliability is a separate choice from DDS DataWriter/DataReader QoS. The wrapper
forwards the supported XML/profile model; it is not an IDL generator or a
complete DDS QoS policy API. Configure keyed/custom type support at the agent
and peers as required by your application.

## Publish and receive CDR

The example's schema is [`ESPOS_Counter`](../examples/Counter.idl): a 32-bit
unsigned index followed by a string. Serialize fields in schema order:

```cpp
std::uint8_t storage[256]{};
dds::CdrWriter cdr(storage); // CDR1 little-endian by default, origin zero.
if (!cdr.u32(42) || !cdr.string("Hello DDS") || !cdr.result()) return;
result = client.publishCdr(writer, cdr.written(), dds::Reliability::Reliable);
if (!result) return;
```

Here `writer` is an already-created DataWriter. The submitted bytes are the CDR
sample body **without a DDS encapsulation header**. The generic agent bridge
used by the examples supplies that header. The examples use CDR1/XCDR1
little-endian bodies; the wrapper does not infer an application schema or
transcode serialized samples to another encoding. Match the peer's type,
representation and byte order explicitly.

`Reliable` waits for the agent's XRCE stream acknowledgement. It does not
acknowledge an external subscriber's application work. `BestEffort` returns
after the datagram is sent and can lose samples. Reliable samples may fragment
within the configured history capacity; best-effort samples must fit a single
slot. Input payload bytes remain caller-owned until `publishCdr` returns.
A timeout after a write can leave delivery uncertain; choose application
idempotency/deduplication before retrying with a new session.

```cpp
void received(const dds::SampleView& sample, void* context) noexcept {
    dds::CdrReader cdr(sample.cdr);
    std::uint32_t index = 0;
    std::string_view message;
    if (!cdr.u32(index) || !cdr.string(message, 200) || !cdr.finish()) return;
    // Copy fields needed after this callback into application-owned storage.
}

result = client.setDataHandler(received, nullptr);
if (!result) return;
dds::ReadOptions read;
read.reliability = dds::Reliability::Reliable;
read.maxSamples = 10;
result = client.requestData(reader, read); // reader is a created DataReader.
if (!result) return;
result = client.poll(100);
```

Data callbacks execute synchronously during **any** operation servicing the
session, including entity RPCs and reliable publishes. Samples are flattened
through Micro CDR's fragment reader into preallocated contiguous scratch;
`SampleView::cdr` expires when the callback returns. Copy required data before
returning. The handler/context must remain valid until replaced or the client
is destroyed. Callbacks are `noexcept`, must finish promptly, and must not
reenter the same client. Reentrant controls return `Busy`.

Read options control XRCE delivery: `maxSamples` defaults to 0xffff (unlimited),
`maxElapsedSeconds` and `maxBytesPerSecond` default to zero (unlimited), and
`minPacePeriodMs` defaults to zero. `cancelData(reader)` cancels an existing
read. Read/cancel success confirms reliable delivery of the control request;
the pinned read API can report agent-side rejection asynchronously. Such
errors surface during a later servicing operation with their agent status.

## Bounds and memory ownership

| Configuration | Default | Bounds/purpose |
| --- | ---: | --- |
| `clientKey` | 0 | Must be changed to a nonzero unique key. |
| `mtu` | 1024 bytes | 128–1024, total slot/datagram budget. |
| `historySlots` | 4 | Power of two, 2–32, in each reliable direction. |
| `maxSampleBytes` | 2048 | 1–65535, also bounded by reliable history capacity. |
| `maxXmlBytes` | 2048 | Scratch budget up to 65535; actual requests must fit history. |
| `rpcTimeoutMs` | 3000 | 1–60000, operation deadline. |
| `sessionAttempts` | 3 | 1–10, session requests at one-second retry spacing within the deadline. |
| `maxSamplesPerOperation` | 64 | 1–4096, bounded callback work. |
| `historyPlacement` | PreferExternal | Bulk histories and XML/sample scratch prefer PSRAM with checked internal fallback. |

The conservative sample bound is `(mtu - 32) * historySlots - 32`; best-effort
samples additionally fit `mtu - 32`. XML/reference data reserves extra control
overhead, so a string equal to the scratch budget may still exceed a stream
request's history bound. Preflight failures return `ResourceLimit` without
transmitting that impossible request. Adjust MTU/history/sample budgets
together; reducing MTU alone can make a previous configuration invalid.

There are seven fallible ownership stages: one internal Pimpl plus six buffers
allocated by `configure`. Receive and best-effort buffers each use
`mtu` bytes. Two reliable histories each use `mtu * historySlots`; XML scratch
uses `maxXmlBytes + 1`, and flattened sample scratch uses `maxSampleBytes`.
Control/session metadata adds overhead. At defaults these buffer capacities
sum to **14,337 bytes**, plus the Pimpl/allocator overhead and socket resources.
This is a capacity model, not a board-wide RAM requirement.

The receive buffer and Pimpl use internal RAM; best-effort output, histories
and XML/sample scratch follow `historyPlacement`. All wrapper allocations use
Grasp. `RequireExternal` disables internal fallback
and returns `NoMemory` when unavailable. There is no per-sample allocation in
the wrapper after successful configuration. Vendor internals retain their
original allocation contracts; the selected core profile uses supplied
buffers. Changing the fixed vendor profile requires reassessing memory and
thread-safety behavior. Socket/resolver resources use their SDK/OS release APIs.

## Lifetimes, failures and shutdown

Use one serialized owner per client and transport/socket. Do not share a raw
UDP socket among clients without an application demultiplexer: each receive
consumes a complete packet. Transport/context must outlive the client and may
not be moved/destroyed while borrowed. The application owns interface setup,
DNS policy, credentials/security and scheduling. The supplied adapter preserves
IPv4/IPv6 peer identity and rejects truncated datagrams atomically. Resolver
calls may block separately from datagram I/O deadlines.

`poll(timeoutMs)` services session traffic for the requested interval;
`poll(0)` is nonblocking. Poll regularly while subscribed so reliable stream
heartbeats/ACKs and data are serviced. A healthy empty poll succeeds. Oversized
or excessive sample callbacks fail explicitly rather than silently discard
application data. Unresolved reliable deadlines, malformed sample reassembly
and transport errors invalidate the local session; reconnect and recreate
entities explicitly before sending more work. Agent entity errors are distinct
from transport/timeout failures.

`disconnect()` performs a bounded DELETE_CLIENT exchange. `reset()` and the
destructor immediately release local owned storage/state without a protocol
cleanup exchange; they never close the borrowed transport. The agent may keep
resources until its own timeout if the client stops abruptly. `reset()` inside
an active callback is ignored; other reentrant operations return `Busy`.
Do not call from an ISR or cache-disabled context.

The provided UDP transport is unencrypted and supplies no DTLS or DDS Security.
This profile does not include standalone RTPS discovery, a server/agent,
serial/TCP transports, request/reply service objects, automatic generated type
bindings or automatic reconnect/replay. Applications may implement another
packet transport through `DatagramTransport` while preserving packet boundaries.

## Sources and validation

The component keeps all pinned upstream files intact; the wrapper's monotonic
clock source replaces upstream `util/time.c` in the selected build without
editing the snapshot. Its communication callbacks are instance-local and do
not use the upstream transport adapter's shared error variable. Build manifests
include the licenses and SHA-256 hashes. The [test suite](../tests/README.md)
covers CDR/reference bytes, malformed inputs, reliable session/control/data
exchanges, real sockets, allocation failures, SDK/QEMU and real-agent roundtrips.
See [recorded results](../tests/VALIDATION.md) for exact evidence
and physical-board limits.

References: [OMG DDS-XRCE 1.0](https://www.omg.org/spec/DDS-XRCE/1.0/),
[Micro XRCE-DDS client documentation](https://micro-xrce-dds.docs.eprosima.com/en/latest/client.html),
and [upstream client](https://github.com/eProsima/Micro-XRCE-DDS-Client).
