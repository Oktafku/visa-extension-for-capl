# Design: VISA instrument control for Vector CANoe, CANalyzer and CANape

- Status: proof of concept, design agreed 2026-12-13
- Not affiliated with Vector Informatik or NI; see the [README's Trademarks section](../README.md#trademarks).
- Scope of this document: what gets built in the PoC, why this way, and what is left for later

## 1. Intent

Test benches often have lab equipment next to the ECU: a temperature chamber, a power supply, a
multimeter. The test script in CANoe or CANalyzer drives the ECU through a Vector network interface,
but the instrument is often driven from somewhere else (LabVIEW, a Python script, the chamber's own
panel). Then the two halves of the test are not in one timeline, and the instrument's readings are not
in the same log as the bus traffic.

This project lets a CAPL script talk to any instrument that VISA can reach (serial, USB, GPIB, LAN) and
pull its readings into the measurement. The first example is a temperature chamber on a USB-RS232
adapter, on the same PC as the Vector interface.

## 2. Goals, non-goals, anti-goals

**Goals (PoC)**
- CAPL functions to open an instrument by its VISA resource name, write commands and read replies.
- No CAPL call ever waits for the instrument. Slow serial replies must not stall the simulation.
- A watch list: the DLL polls chosen queries (for example actual temperature every second) and CAPL
  reads the latest value instantly.
- An example CAPL chamber node that publishes readings as system variables, and an example test that
  sets a target temperature and waits for it.
- A chamber simulator, so the whole chain can be tried without hardware.
- Automated tests for the core and a CI build of 64-bit and 32-bit Windows DLLs.

**Non-goals (PoC)**
- CANape support (phase 2, see section 8).
- Binary protocols such as Modbus RTU (text protocols only in the PoC: SCPI and ASCII command sets).
- Instrument discovery, an installer, signed binaries.
- Drivers for specific chamber models. Chamber commands live in the CAPL script.

**Anti-goals**
- Anything that can crash or freeze the CANoe real-time kernel.
- Shipping Vector or NI files, or depending on one VISA vendor.
- Claims about chambers or tools the project has not been tested with.

## 3. Constraints from the tools

From the CANoe/CANalyzer 19.4 help, CAPL DLL pages:

1. CAPL calls DLL functions through an exported function table (`caplDllTable4`). The DLL is linked with
   `#pragma library("...")` in the CAPL program or in the Options dialog.
2. In the real-time part (Simulation Setup, or the transmit branch in CANalyzer), DLL functions run in a
   high-priority thread. "File accesses and other blocking calls are prohibited", and dynamic memory
   management is not recommended there.
3. A DLL may use its own threads, but it must not call CAPL callbacks from them. The documented way is a
   CAPL timer that asks the DLL whether data is ready, with a mutex inside the DLL.
4. CANoe DE 18 made the 64-bit real-time kernel the default; custom DLLs must then be 64-bit. The 32-bit
   kernel still exists for some setups, so both builds are needed.

From the VISA specification as implemented by NI-VISA, Keysight IO Libraries and R&S VISA: the same C API
(`viOpenDefaultRM`, `viOpen`, `viWrite`, `viRead`, `viSetAttribute`, ...) is exported by `visa64.dll`
(64-bit) and `visa32.dll` (32-bit) on Windows.

## 4. Approaches considered

| Approach | Covers | Trade-off | Decision |
|---|---|---|---|
| **A. C/C++ DLL: shared core, thin adapter per tool** | CANoe and CANalyzer (CAPL), CANape later, any CANoe version with CAPL DLLs | Native code inside the tool's process: must be defensive, needs 32/64-bit builds | **Chosen** |
| B. Separate bridge process (Python + PyVISA) talking to CANoe over FDX or COM | CANoe; CANalyzer and CANape unclear | Crash-isolated, but one more process to start and configure on every bench, plus latency | Rejected for the PoC |
| C. CANoe Python application model importing PyVISA | CANoe with Python support only | Little code, but the CANoe help warns that Python modules that load DLLs can crash the RT kernel on repeated runs; not in CANalyzer or CANape | Rejected |
| D. Plain CAPL with the built-in RS232 functions | CANoe, serial instruments only | No extra code, but no USB, GPIB or LAN instruments and no VISA aliases | Mentioned in the README as the no-install option for serial-only setups |

## 5. Design

### 5.1 Parts

```
src/core/      portable C++17: VISA loader, session table, worker threads, options parser
src/capl/      Windows DLL: CAPL export table + thin wrappers around the core
capl/          CAPL include file and examples (chamber node, test module)
sim/           Python chamber simulator (TCP socket, optional serial port)
tests/         core unit tests with a fake VISA backend; simulator tests
```

### 5.2 Loading VISA

The core loads VISA when the first instrument is opened, on the worker thread: `visa64.dll` or
`visa32.dll` on Windows, `libvisa.so` on Linux. It declares only the functions and constants it uses
(values taken from the VISA specification, cross-checked against PyVISA's constants). If no VISA is
installed, the open fails with a clear error and CANoe keeps running.

### 5.3 Sessions and threads

- Fixed table of 8 sessions, created at DLL load. Handles are 1..8; 0 is never valid.
- Each open session has one worker thread. The worker opens the VISA session, applies the options, then
  serves a queue of jobs (write, query) and the watch list.
- CAPL calls only copy data in or out under a short mutex lock. All VISA I/O happens on the worker.
- Fixed sizes, no allocation in CAPL-called paths: 32 queued jobs, 32 remembered results, 16 watches per
  session, 1024-byte commands and replies.
- On the first open the DLL pins itself in memory, so a worker can never run inside an unloaded DLL.
  Side effect: to replace the DLL file, restart CANoe.

### 5.4 Closing

- `visaClose(h)` returns at once. The worker finishes its current I/O, sends the writes that are still
  queued (for example a final stop command), skips queued queries and reads, closes the VISA session and
  frees the slot.
- `visaCloseAll(waitMs)` closes everything and waits up to `waitMs` for the workers to finish. Call it in
  `on stopMeasurement`.

### 5.5 Text framing

- Options string, keys separated by `;`: `baud`, `databits`, `parity` (none/odd/even), `stopbits`
  (1/1.5/2), `flow` (none/xonxoff/rtscts), `term` (CR, LF, CRLF, none or one byte as `0xNN`; appended
  to each write, default LF), `readterm` (CR, LF, none or one byte as `0xNN`, for example `0x03` for
  ETX; default is the last character of `term`), `timeout` (ms, default 2000).
- Serial settings are applied only to serial (ASRL) resources.
- The DLL appends the write terminator itself and turns off VISA's own end-of-write handling, so VISA
  vendors behave the same.
- Reads stop at the read terminator; trailing CR and LF are stripped from the reply. With
  `readterm=none` a reply ends at the timeout.
- On serial ports and raw TCP sockets (`::SOCKET`) the worker drops input that is already waiting before
  each command. After a timeout it first waits until the line has been quiet for up to 1 s (or the
  timeout, if shorter); after a reply too long for the buffer, for 50 ms. A late answer that arrives
  before the next command is sent is dropped; one that arrives later can still be taken for the next
  reply. The quiet period is a heuristic, not a guarantee. Other interfaces (GPIB, USB, VXI-11, HiSLIP)
  are not drained, because a read without a query can make an instrument log an error there.

### 5.6 CAPL functions

All functions return a negative error code on failure. CAPL passes arrays as pointers only, so every
output buffer comes with its size; the include file wraps these with `elcount()`.

| CAPL signature | Returns |
|---|---|
| `long visaOpen(char resource[], char options[])` | handle 1..8 |
| `long visaState(long h)` | 0 opening, 1 ready, or the error that ended the session |
| `long visaWrite(long h, char command[])` | job id > 0 |
| `long visaQuery(long h, char command[])` | job id > 0 |
| `long visaRead(long h)` | job id > 0; reads one reply without writing (multi-line or unsolicited replies) |
| `long visaResult(long h, long jobId, char reply[], long size)` | 0 pending, 1 done (reply copied), or error |
| `long visaWatch(long h, char command[], long periodMs)` | watch id 1..16 |
| `long visaWatchRead(long h, long watchId, char reply[], long size)` | reading number (1, 2, ...), 0 if no reading yet, or the error of the last attempt |
| `long visaWatchAge(long h, long watchId)` | milliseconds since the latest reading arrived, or error |
| `long visaLastError(long h, char text[], long size)` | last status code; text copied |
| `long visaClose(long h)` | 0 |
| `long visaCloseAll(long waitMs)` | number of sessions that were open |
| `long visaField(char text[], long index, float& value)` | 1 if field `index` of a comma, semicolon or space separated reply is a number, else 0 |
| `long visaVersion()` | DLL version number |

Error codes (also defined as constants in `capl/VisaExtension.cin`): -1 bad handle, -2 not ready,
-3 queue full, -4 unknown or expired job, -5 timeout, -6 VISA error (see `visaLastError`), -7 VISA not
installed, -8 no free session, -9 bad argument, -10 closed.

### 5.7 CAPL side

- `capl/VisaExtension.cin`: links the DLL, defines the error constants and wrappers that pass `elcount()`.
- `capl/VisaTestHelpers.cin`: `visaQueryWait()` for test modules. It waits with `TestWaitForTimeout()`,
  which lets the rest of the simulation run.
- `capl/ChamberNode.can`: defines the `Chamber` system variables at measurement start
  (`TempActual`, `TempSetpoint`, `RunRequest`, `Running`, `ReadingAgeMs`, `Status`, `Error`), watches
  the readings, sends a new setpoint when `Chamber::TempSetpoint` changes, and sends start or stop when
  `Chamber::RunRequest` is set to 1 or 0. Uses only the string-based system variable
  functions, so no `.vsysvar` file is needed.
- `capl/ChamberTest.can`: test module example. Sets 85 °C, waits until the reading is within ±1 °C or a
  timeout passes, then marks where the ECU checks go. Test modules exist only in CANoe; the chamber node
  itself is timer-driven and also runs in a CANalyzer transmit-branch program block.
- `capl/SmokeTest.can`: smallest possible check for a first tester: prints the DLL version, opens the
  simulator, sends `*IDN?` and prints the reply.

Readings are timed when the DLL receives them. `visaWatchAge` gives the age in milliseconds, so CAPL can
work out the instrument time as `timeNow()` minus the age. Conversion to measurement time inside the DLL
is not in the PoC.

The CAPL files cannot be compiled in CI. They are marked untested until someone runs them in CANoe or
CANalyzer.

### 5.8 Simulator

`sim/chamber_sim.py`, Python 3 standard library only (pyserial optional for serial ports).

- Listens on TCP `127.0.0.1:5025`; VISA resource `TCPIP0::127.0.0.1::5025::SOCKET`. With `--serial COM5`
  it serves a serial port instead, for example one end of a virtual null-modem pair.
- Commands (SCPI style, one per line, LF terminated): `*IDN?`, `TEMP?`, `TEMP:SET <degC>`, `TEMP:SET?`,
  `RAMP <degC per min>`, `RAMP?`, `RUN 1|0`, `RUN?`, `STAT?`, `ERR?`.
- Temperature moves toward the setpoint at the ramp rate while running.
- Fault injection: `--latency-ms` delays every reply, `--drop-every N` ignores every Nth query so the
  caller sees a timeout.

This is a made-up command set for testing. Real chambers use their own; the README says so.

## 6. Testing

- Core unit tests run against a fake VISA backend that implements the same function table: open, write,
  read with terminator, delays and timeouts. They cover options parsing, queueing, results, watches,
  timeouts, queue overflow, close and close-all, and field parsing.
- Simulator tests (pytest) cover the command set, ramping and fault injection.
- CI: Linux job builds and runs the core tests and the simulator tests; Windows job builds the 64-bit and
  32-bit DLLs with MSVC, runs the core tests and uploads the DLLs as build artifacts.
- Manual end-to-end (needs Windows with VISA and CANoe or CANalyzer): simulator on TCP, chamber node,
  example test. Then the same against a real chamber.

## 7. Risks

| Risk | Mitigation |
|---|---|
| A fault in the DLL stops the CANoe RT kernel | No exceptions across the DLL boundary, bounds checks on every buffer, fixed tables, the RT thread never does I/O |
| VISA vendors differ in serial end-of-line handling | DLL appends terminators itself and sets the END attributes explicitly |
| Testers run an older or 32-bit CANoe | Both builds; the examples aim to use only long-standing CAPL features (not yet checked in an older CANoe) |
| The export table layout differs between CANoe versions | Layout follows the documented table (`CAPL_DLL_INFO4`); the smoke test is the first thing a tester runs |
| Company PCs block unsigned DLLs downloaded from CI | README explains building from source with Visual Studio; signing stays out of the PoC |
| Chamber protocols with framing the text API can't express (binary, checksums) | `0xNN` terminators and `visaRead` cover STX/ETX and multi-line ASCII; binary waits for a tester who needs it |

## 8. Later

- **CANape adapter.** CANape has its own DLL interface (functions return `double`, arguments by value or
  by reference; Vector application note AN-IMC-1-012). A second adapter on the same core can expose
  watch readings as doubles for virtual signals.
- Binary protocol support (raw byte queries, Modbus RTU helpers).
- Chamber profiles for common controllers, added only with a manual and a tester.
- Resource discovery (`viFindRsrc`) as a non-blocking job.

## 9. Left to the builder

File and class names inside `src/`, the test framework (none needed beyond a small assert helper), CMake
structure, CI details, and simulator internals, as long as sections 5 and 6 hold.
