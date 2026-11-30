# ESP-IDF DDS-XRCE round-trip example

This standalone application uses `dds`, Grasp and the SDK's
`protocol_examples_common` network helper. It connects to an external XRCE
agent, creates participant/topic/publisher/subscriber/writer/reader entities,
publishes a little-endian CDR counter (`42`) plus a client-specific string,
copies the returned sample in a callback, then cancels data, deletes its
participant and disconnects. Success logs `DDS_ESP_EXAMPLE_OK`.

With ESP-IDF 6.1 activated:

```sh
cd ESPOS/examples/dds/esp_idf
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p YOUR_PORT flash monitor
```

Configure your board's Wi-Fi or Ethernet in **Example Connection
Configuration**. In **DDS-XRCE example**, set the agent hostname/IP, UDP port
(default 8888), a **nonzero client key unique among active agent clients**, and
DDS domain (0–232). The default placeholder host refuses network startup.
The reliable checkbox controls XRCE stream reliability; DDS endpoint QoS is
separately determined by the entity XML/agent configuration.

The DDS type and topic are both `ESPOS_Counter`, using the
[`Counter.idl`](../Counter.idl) schema: a CDR1 `uint32` followed by a CDR string.
Start the external agent as described in the [DDS examples guide](../README.md).
Other DDS participants need matching type/topic and QoS settings. The optional
**agent participant profile reference** chooses a participant profile already
loaded by the agent; leave empty to use inline participant XML. Publisher and
subscriber use empty XML strings for default QoS, as supported by the pinned
client.

Calls and callbacks run only on `app_main`. Received byte/string views borrow
client scratch and expire on callback return; this example copies the expected
sample before returning and never reenters the client. The receive phase is
bounded to five seconds, in addition to configured RPC deadlines. The supplied
24 KiB main stack leaves room for application, session and SDK calls. Grasp owns
session/history/scratch allocations; network driver resources follow SDK
allocation contracts. A scope guard attempts session cleanup on normal early
returns while the session is still connected. Failed/ambiguous remote
operations are not automatically replayed.

No persistent NVS is erased on initialization failure. The DDS library itself
does not initialize Wi-Fi, run the agent, create background tasks, or provide
DTLS/DDS Security. This example uses unencrypted UDP and performs no board
network operation during build-only verification.
