# DDS-XRCE examples

These examples use an **external DDS-XRCE agent**. They create a participant,
topic, publisher/subscriber and writer/reader; request data, publish a counter
sample, verify its roundtrip, and clean up. They do not implement standalone
RTPS discovery or start an agent in firmware. See the [API guide](../docs/dds.md)
for ownership, delivery guarantees and resource limits.

The sample schema is [`Counter.idl`](Counter.idl): `ESPOS_Counter` has a 32-bit
unsigned index and a string. CDR1 little-endian bodies omit encapsulation;
the agent bridge supplies the DDS header. Other DDS peers need matching type,
topic and serialization/QoS settings.

## Native Windows / Linux

Requires CMake 3.22+, a C++20 compiler with C99 support, and an external 3.x agent
compatible with Micro XRCE-DDS Client 3.0.1. Production builds require no agent
development libraries or network downloads.

```sh
cmake -S ESPOS/examples/dds/native -B ESPOS/build/dds-example
cmake --build ESPOS/build/dds-example --config Release
```

Start your agent in a separate terminal, for example:

```sh
MicroXRCEAgent udp4 -p 8888
```

From another terminal run the generated `dds_example` executable (under
`Release/` for Visual Studio generators, with `.exe` on Windows):

```sh
dds_example 127.0.0.1 8888 0x45535001
dds_example 127.0.0.1 8888 0x45535002 best-effort "Hello DDS" 0 512
```

Arguments are `HOST PORT UNIQUE_CLIENT_KEY [reliable|best-effort [TEXT [DOMAIN
[MTU]]]]`. Defaults use reliable XRCE delivery, domain 0 and MTU 512 with eight
history slots. The program checks the returned index (42) and text and reports
`DDS_EXAMPLE_OK` on success. Best-effort samples must fit one datagram; larger
reliable samples can fragment within the configured history/sample bound.
Use a distinct nonzero client key for every active client. The example topic
and DDS type name are both `ESPOS_Counter`.

Optional `DDS_PARTICIPANT_PROFILE` in the launch environment selects an
agent-loaded participant profile instead of participant XML. Load the profile
at your agent, e.g. with its `-r FILE` option. This permits interface/security
policies to be chosen on the agent. The test suite uses a UDP loopback-only
profile; the agent's own listen address and DDS participant interfaces are
separate configuration concerns. Default agent discovery may announce on your
configured DDS network. The sample UDP link itself is unencrypted.

## ESP-IDF

See [`esp_idf/README.md`](esp_idf/README.md) for network setup, menuconfig
variables and a complete single-task firmware example. In a generated ESP-OS
project, **Libraries → DDS-XRCE** supplies the code and Grasp dependency;
application networking and session startup remain explicit. An ESP32 client
must point at the agent host's reachable IP rather than its own loopback.

The included vendor sources and licenses are sufficient to build the firmware
offline. The PC agent is installed separately, as described in the
[upstream installation guide](https://micro-xrce-dds.docs.eprosima.com/en/latest/installation.html).
The recorded interoperability test used Agent 3.0.2/Fast DDS 3.3; see the
[validation record](../tests/VALIDATION.md). Hardware network
and PSRAM behavior require board validation beyond native/emulator tests.
