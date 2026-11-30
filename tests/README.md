# DDS-XRCE test suite

The suite uses the actual ESP-OS wrapper, bundled XRCE/CDR sources, Grasp, and
UDP adapter. See [the API guide](../docs/dds.md),
[examples](../examples/README.md), and [recorded results](VALIDATION.md).
It validates the selected embedded DDS-XRCE profile, not a standalone RTPS
implementation or DDS conformance certification.

## Native

Use a C/C++20 toolchain, CMake, Ninja and Python. The default suite performs no
downloads and needs no running agent:

```powershell
./ESPOS/components/dds/tests/run_native.ps1 -VcVersion 14.44 -Jobs 2
```

```sh
python3 ESPOS/components/dds/tests/run_native.py --jobs 2
python3 ESPOS/components/dds/tests/run_native.py \
  --build-dir ESPOS/build/dds-linux-asan --sanitizers --jobs 2
```

Runners accept local CMake/CTest/build paths. Production C++ is compiled without
exceptions, and Release test assertions remain enabled. `results.xml` and
`Testing/Temporary/LastTest.log` in each build identify the exact checks. Keep
separate build directories for different platforms/configurations.

| Area | Validation |
| --- | --- |
| CDR | Primitive limits, both byte orders, padding/alignment, strings/sequences, sticky errors/truncations, exact comparison with Micro CDR, fixed-seed malformed inputs |
| Session | Independent literal packet peer: CREATE/DELETE session, reliable ACK/status, XML/profile entities, agent errors, reliable/best-effort publish, reads/callbacks/reentrancy, deadlines, lifecycle cycles |
| UDP | Actual IPv4/IPv6 loopback, source identity, zero-length datagrams, atomic truncation errors, nonblocking/deadline and close/reopen guards |
| Allocation | Real Grasp ESP allocation backend with an injected SDK heap: all seven ownership stages, strict PSRAM failure, invalid-input no-I/O guards and 256 ownership cycles |
| Packaging | All pinned vendor file hashes, licenses, public/config headers, recursive documentation links and native example compilation |

The fake-heap target replaces SDK allocation/time functions only. Fixtures use
independent host allocations; they do not prove physical PSRAM behavior. The
session peer writes wire bytes independently rather than serializing replies
with the production XRCE codec. CDR malformed trials do not constitute a fuzz
certification of every vendor protocol path.

## Actual agent interoperability

This is **opt-in** and starts only its own test agent. Supply a compatible
installed Agent 3.x executable; neither runner installs it or changes a system
service. The recorded Linux run used Agent 3.0.2 backed by Fast DDS 3.3.

```sh
python3 ESPOS/components/dds/tests/run_native.py \
  --agent /path/to/MicroXRCEAgent
```

Use `--agent-library-path` for an isolated Linux dependency prefix if needed.
Windows equivalents are `-Agent` and `-AgentLibraryPath`. The
[peer script](agent_interop_test.py) creates its own ephemeral XRCE port,
passes the [DDS loopback participant profile](agent_loopback.xml), checks
reliable/best-effort and fragmented sample roundtrips, and verifies a missing
profile is reported as an agent rejection. It records JSON/logs and stops the
agent it owns, including failure paths.

Participant interface restrictions and the agent's listen interface are
separate. The supplied profile restricts DDS participant traffic to loopback;
stock agents may bind their XRCE UDP listener on all interfaces. The recorded
test used a cache-only one-line listener restriction to loopback, with no
protocol edits. Run optional tests in an appropriate isolated environment.
No public DDS domain or existing agent is contacted by these tests.

## ESP-IDF / emulator

With the installed SDK and bundled QEMU:

```sh
python ESPOS/components/dds/tests/run_firmware.py --target esp32s3
python ESPOS/components/dds/tests/run_firmware.py --target esp32p4 --build-only
```

The [firmware fixture](firmware/main/main.cpp) exercises CDR, configuration,
actual Grasp allocations, independent literal XRCE messages and callback
lifetime/guard behavior. It initializes no physical network. Its finite
[runner](run_firmware.py) records logs, waits for completion, and stops only the
QEMU child it created. Platform socket/time sources compile against the actual
SDK. Board Wi-Fi/Ethernet, timing, PSRAM placement, long-running agent recovery
and deployment security remain separate validation.
