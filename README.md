# DDS-XRCE for ESP-OS

C++20 DDS-XRCE client for an external DDS agent. The ESP-OS API supplies checked
Grasp ownership, bounded CDR helpers, and native/ESP-IDF UDP adapters. Reliable
and best-effort session streams, fragmentation and entity operations use the
included **Micro XRCE-DDS Client 3.0.1** and **Micro CDR 2.0.2** sources.

- [API and integration guide](docs/dds.md)
- [Native and ESP-IDF examples](examples/README.md)
- [Tests and validation](tests/README.md)
- [Pinned source hashes](UPSTREAM.json)
- [ESP-OS license](LICENSE.md), [client license](vendor/microxrcedds_client/LICENSE),
  [Micro CDR license](vendor/microcdr/LICENSE)

The snapshots are physically included, build offline, and retain their upstream
Apache-2.0 licenses. ESP-OS files use MIT. No source is fetched while building.
The selected vendor profile uses supplied buffers and an instance-local
communication adapter; no global allocator hook is installed.

Enable **Libraries → DDS-XRCE** in Project Creator; Grasp is included
automatically. YAML uses `libraries.dds: true`; component code uses
`REQUIRES dds`, `#include <Dds.h>`, namespace `dds`, or native target `dds::dds`.
Selecting the library does not initialize networking or start an agent.

This is the **DDS-XRCE client/agent profile**, not a standalone DDS/RTPS
participant. It supports six entity kinds through XML, profile references where supported,
CDR publish, request/cancel data, and synchronous callback polling. One owner
serializes each client/socket; no background task or automatic reconnect/replay
is created. The supplied UDP link is unencrypted and has no DDS Security/DTLS.
