# DDS-XRCE validation record

Recorded on 2026-11-26. See [test commands](README.md) and the
[supported profile and API](../docs/dds.md). All results below apply to
the DDS-XRCE client with an agent, rather than an independent RTPS participant.

## Host tests

| Configuration | Result | Coverage |
| --- | --- | --- |
| Windows, MSVC 14.44, Release | 5/5 CTests passed | CDR, session, UDP, allocation/transport faults, package contract |
| Linux, GCC 15.2, AddressSanitizer and UndefinedBehaviorSanitizer | 6/6 CTests passed | Same suite plus real-agent interoperability; no sanitizer findings |
| Project Creator, Windows | 12/12 CTests passed | Settings, CLI, selection, export, regeneration, preserved-file guards and UI callbacks |
| Firmware configuration parser | 33/33 tests passed | DDS selection, Grasp dependency and parser compatibility |
| SDK component selection matrix | 3/3 configurations passed | Minimal without DDS, minimal with DDS, full with Wi-Fi and DDS |

The native suite reports 20,476 CDR checks (including 20,000 malformed-input
trials), 236 session checks with 32 session cycles, 70 actual UDP checks, and
3,152 fault checks with seven allocation stages and 256 ownership cycles.
Production C++ sources compile with exceptions disabled. Linux builds use
warnings as errors. The package test verifies all **384 original vendor files**
against the pinned SHA-256 inventory and checks local documentation links.

Evidence is under `ESPOS/build/dds-native`, `ESPOS/build/dds-linux-asan`,
`ESPOS/build/project-creator/dds-creator-results.xml`,
`ESPOS/build/dds-creator-python.log` and `ESPOS/build/dds-selection-qa` in this
workspace. Project Creator also passed an actual headless UI generation with
the DDS-XRCE checkbox selected and Grasp included automatically.

## Independent agent round trips

The Linux suite launches and stops its own **Micro XRCE-DDS Agent 3.0.2**,
using Fast DDS 3.3.0 and Fast CDR 2.3.5. These are test-only cached dependencies,
not firmware dependencies or a system service.

| Operation | Result |
| --- | --- |
| Reliable writer-to-reader round trip, MTU 512, 27-byte text | Passed |
| Best-effort writer-to-reader round trip, MTU 512, 30-byte text | Passed |
| Fragmented reliable round trip, MTU 256, 891-byte text | Passed |
| Nonexistent participant profile | Reported an agent rejection with a nonzero agent status, separately from timeout |

Each successful test creates DDS entities, sends the counter-and-string CDR
sample through the agent's DDS middleware, receives and checks both fields,
and removes its entities. The test uses a separate domain and a DDS transport
profile restricted to IPv4 loopback. A recorded test-only change binds the
agent's UDP listener to loopback too; it makes no wire-protocol changes.
The optional agent logger is disabled because the cached distribution's
logging dependency has a different API. The DDS middleware remains enabled.

`ESPOS/build/dds-linux-asan/agent-interop/results.json` records all four passes
and confirms that the owned agent stopped. Its sibling logs contain individual
round-trip results and the expected negative-case rejection. Agent provenance,
package versions and test overlays are recorded in `.cache/dds-agent`.

## ESP-IDF and QEMU

| Configuration | Result |
| --- | --- |
| ESP32-S3, ESP-IDF 6.1, actual FreeRTOS/Grasp, QEMU | 367 checks passed; 20 ownership cycles |
| ESP32-P4, ESP-IDF 6.1 | Firmware fixture compiled and linked |
| ESP32-S3 SDK network example, reliable mode | Compiled and linked; 827,120-byte image |
| ESP32-S3 SDK network example, best-effort mode | Compiled and linked; 827,296-byte image |

The S3 fixture uses an independent scripted XRCE wire peer. Its internal heap
was **380,676 bytes before and after** the ownership cycles; minimum remaining
stack was **14,208 bytes** from a 16 KiB test task. The final S3 image is
296,896 bytes and the P4 image is 333,344 bytes. The owned QEMU process stopped
after the test.

Both final firmware fixtures and the best-effort network example contain the
final common-buffer initialization and transport-failure guards. The reliable
network example was built just before these common implementation changes;
its example source and public API are unchanged. Exact image hashes and this
distinction are recorded in `ESPOS/build/dds-example-s3/validation.json`.

Firmware evidence is in `ESPOS/build/dds-firmware-esp32s3-final.log`,
`ESPOS/build/dds-firmware-esp32p4-final.log`,
`ESPOS/build/dds-qa-esp32s3/qemu.log` and `ESPOS/build/dds-example-s3`.

## Scope

No physical board was flashed. Physical Wi-Fi, external PSRAM, deployment
latency and multi-vendor agent compatibility remain unmeasured. These tests
are evidence for the documented profile, not DDS certification. UDP is
unencrypted; this component does not provide DDS Security or DTLS. The bounded
stream capacities, single-owner contract and explicit reconnect requirement
are documented in the API guide.
