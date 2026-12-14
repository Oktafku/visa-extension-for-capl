# VisaExtension for CANoe and CANalyzer

A DLL that lets CAPL scripts control lab instruments through VISA without blocking the measurement.

It is meant for benches where a test script drives the ECU through a Vector network interface and also
has to drive an instrument on the same PC, for example a climatic chamber on a USB-to-RS232 adapter.
With this DLL the chamber is driven from the same CAPL program, and its readings land in the same
measurement as the bus traffic.

**Status: proof of concept.** The C++ core has automated tests, which run against a simulated VISA
library on Linux and Windows CI. The DLL and the CAPL files have not been run in CANoe or CANalyzer
yet. If you try them, please [open an issue](#help-test-it) with what worked and what did not.

This project is not affiliated with Vector Informatik or NI. See [Trademarks](#trademarks).

## What is in the box

- `VisaExtension.dll` (64-bit and 32-bit): CAPL functions to open a VISA resource, send commands and
  read replies. No call waits for the instrument: each session has its own worker thread, CAPL queues a
  job and picks up the result later, or reads the latest value of a watch (a query the DLL repeats in
  the background, for example once a second).
- `capl/VisaExtension.cin`: include file that links the DLL and defines the return codes.
- `capl/SmokeTest.can`: prints the DLL version and an instrument's `*IDN?` reply.
- `capl/ChamberNode.can`: mirrors a chamber in system variables (`Chamber::TempActual`,
  `Chamber::TempSetpoint` and more), so test modules and panels need no VISA code.
- `capl/ChamberTest.can`: test module example that sets 85 degC and waits for a fresh reading within
  1 degC (CANoe only, since CANalyzer has no test modules).
- `capl/VisaTestHelpers.cin`: `visaQueryWait()` for test modules.
- `sim/chamber_sim.py`: a chamber simulator, so everything can be tried without hardware.

The DLL loads the VISA library that is installed on the PC at run time (`visa64.dll` or `visa32.dll`),
so it is not tied to one VISA vendor and includes no Vector or NI files. So far it has only been tested
against a simulated VISA library.

If your instrument is on a serial port and you use CANoe, CAPL's own RS232 functions may be all you
need. This DLL is for the cases where you want VISA: one API and the same resource names for serial,
LAN and other interfaces, plus calls that never wait for the instrument.

## Quick start

1. Get the DLLs: download `VisaExtension-x64` and `VisaExtension-Win32` from the latest successful run
   on the repository's Actions tab (needs a GitHub login), or [build them](#building). Put them in
   `bin\x64\` and `bin\Win32\` next to the `capl` folder.
2. Install a VISA library on the PC, for example NI-VISA, Keysight IO Libraries Suite or R&S VISA.
3. Start the simulator (Python 3): `python sim/chamber_sim.py`
4. Add `capl/SmokeTest.can` as a node in CANoe, or as a program node in CANalyzer, and start the
   measurement. The Write window should show the DLL version and `VisaExtension,ChamberSim,0,0.1`.
5. Next, add `capl/ChamberNode.can`, and in CANoe a test module with `capl/ChamberTest.can`. Start the
   simulator with `--ramp 60` to make the 85 degC test take about a minute.

For a real chamber, change the resource, options and commands at the top of `ChamberNode.can` to match
your controller's manual. The simulator's commands are made up.

## Example

```c
includes
{
  #include "VisaExtension.cin"
}

variables
{
  long gHandle;
  long gWatch;
  long gLastReading;
  msTimer tCycle;
}

on start
{
  // A serial chamber on COM3 would be visaOpen("ASRL3::INSTR", "baud=9600;term=CRLF")
  gHandle = visaOpen("TCPIP0::127.0.0.1::5025::SOCKET", "");
  gWatch = 0;
  gLastReading = 0;
  setTimer(tCycle, 250);
}

on timer tCycle
{
  char reply[256];
  double temp;
  long reading;

  if (gWatch == 0 && visaState(gHandle) == 1)
    gWatch = visaWatch(gHandle, "TEMP?", 1000);   // the DLL asks once a second
  if (gWatch > 0)
  {
    reading = visaWatchText(gHandle, gWatch, reply);
    if (reading > 0 && reading != gLastReading && visaField(reply, 0, temp) == 1)
    {
      gLastReading = reading;
      write("Chamber %.2f degC", temp);
    }
  }
  setTimer(tCycle, 250);
}

on stopMeasurement
{
  visaCloseAll(500);
}
```

## CAPL functions

All functions return a negative error code on failure. Functions that copy text take the buffer size;
the include file has wrappers that pass it for you (`visaResultText`, `visaWatchText`,
`visaErrorText`).

| Function | Returns |
|---|---|
| `long visaOpen(char resource[], char options[])` | handle 1..8; the session opens in the background |
| `long visaState(long h)` | 0 opening, 1 ready, or the error that ended the session |
| `long visaWrite(long h, char command[])` | job id |
| `long visaQuery(long h, char command[])` | job id; the reply is fetched with `visaResult` |
| `long visaRead(long h)` | job id; reads one reply without writing (multi-line or unsolicited replies) |
| `long visaResult(long h, long jobId, char reply[], long size)` | 0 pending, 1 done (reply copied), or error |
| `long visaWatch(long h, char command[], long periodMs)` | watch id 1..16 |
| `long visaWatchRead(long h, long watchId, char reply[], long size)` | reading number (1, 2, ...), 0 before the first reading, or the error of the last attempt |
| `long visaWatchAge(long h, long watchId)` | ms since the latest good reading, or error |
| `long visaLastError(long h, char text[], long size)` | last error code, text copied; `h = 0` for errors from `visaOpen` |
| `long visaClose(long h)` | 0; returns at once, the worker sends queued writes and closes the session |
| `long visaCloseAll(long waitMs)` | number of sessions it closed; waits up to `waitMs` for the workers |
| `long visaField(char text[], long index, float& value)` | 1 if field `index` (from 0) is a number, else 0 |
| `long visaVersion()` | DLL version number |

Error codes: -1 bad handle, -2 not ready, -3 queue or watch table full, -4 unknown or expired job,
-5 timeout, -6 VISA error (see `visaLastError`), -7 VISA not installed, -8 no free session, -9 bad
argument, -10 closed.

`visaField` splits a reply at commas, semicolons and spaces and always reads `.` as the decimal point,
whatever the Windows locale.

### Options

The second argument of `visaOpen` is a list of `key=value` pairs separated by `;`. Keys and values are
not case sensitive.

| Key | Values | Default |
|---|---|---|
| `baud` | bits per second | 9600 |
| `databits` | 5 to 8 | 8 |
| `parity` | `none`, `odd`, `even` | `none` |
| `stopbits` | `1`, `1.5`, `2` | `1` |
| `flow` | `none`, `xonxoff`, `rtscts` | `none` |
| `term` | `CR`, `LF`, `CRLF`, `none` or one byte as `0xNN`; appended to every write | `LF` |
| `readterm` | `CR`, `LF`, `none` or `0xNN`; a read ends at this byte (with `none`, at the timeout) | last byte of `term` |
| `timeout` | ms per read or write | 2000 |

The serial settings apply only to serial (`ASRL`) resources. Trailing CR and LF are removed from
replies.

## How it works

- One worker thread per session does all VISA calls. CAPL calls only queue jobs or copy finished
  results, so the measurement never waits on serial I/O.
- Fixed tables: 8 sessions, 32 queued jobs and 32 remembered results per session, 16 watches per
  session, replies up to 1023 characters. Apart from the first call, which creates the session table,
  and `visaOpen`, which starts a thread, CAPL calls do not allocate memory.
- On serial ports and raw TCP sockets the worker drops input that is already waiting before each
  command. After a timeout it first waits until the line has been quiet for up to 1 s (or the timeout,
  if shorter). A late answer that arrives before the next command is sent is dropped; one that arrives
  later can still be taken for the next reply, so set `timeout` longer than the instrument's slowest
  answer. Send commands that the instrument answers (for example a chamber that answers a new setpoint
  with `OK`) with `visaQuery`, not `visaWrite`. For multi-line replies, queue the `visaRead` calls right
  after their `visaQuery`.
- `visaClose` and `visaCloseAll` still send writes that were queued before the close, for example a
  final stop command. Queued queries are skipped.
- The DLL never calls into CAPL from its threads. CAPL polls, for example from a timer.
- Watch readings are timed when the DLL receives them. `visaWatchAge` gives their age, so CAPL can
  compute when a reading was taken.
- The DLL loads `visa64.dll` (64-bit) or `visa32.dll` (32-bit) when the first session opens. To use a
  different VISA library, set the environment variable `VX_VISA_LIBRARY` to its full path before
  starting CANoe.
- On the first `visaOpen` the DLL pins itself in memory until CANoe exits, so a worker thread can never
  run inside an unloaded DLL. To replace the DLL file, close CANoe first.

## Simulator

```
python sim/chamber_sim.py [--port 5025] [--serial COM5 --baud 9600] [--ramp 5] [--start-temp 23]
                          [--latency-ms N] [--drop-every N]
```

It serves `TCPIP0::127.0.0.1::5025::SOCKET`, or a serial port with `--serial` (needs `pip install
pyserial`; a virtual null-modem pair lets CANoe and the simulator share one PC). Commands, one per line:
`*IDN?`, `TEMP?`, `TEMP:SET <degC>`, `TEMP:SET?`, `RAMP <degC per min>`, `RAMP?`, `RUN 1|0`, `RUN?`,
`STAT?` (`STOPPED`, `RAMPING` or `STABLE`) and `ERR?`. The temperature moves toward the setpoint at the
ramp rate while running.

For fault tests, `--latency-ms` delays every reply and `--drop-every N` ignores every Nth query, so the
caller sees a timeout.

## Limits of this proof of concept

- Not yet run in CANoe or CANalyzer. The DLLs from CI are unsigned; if your PC only allows signed DLLs,
  build them yourself.
- Text protocols only (SCPI and ASCII command sets). Chambers whose controllers only speak Modbus RTU
  or another binary protocol are not supported yet.
- The examples use serial and TCP/IP socket resources. The resource string goes to VISA unchanged, so
  GPIB or USB instruments may work as well; that is untested.
- Handles are slot numbers. After `visaClose`, a new `visaOpen` can get the same number, so drop old
  handles.
- Watches run until the session closes; there is no call to remove one.
- Late answers are only handled on serial ports and raw TCP sockets (`::SOCKET`), not on GPIB, USB or
  other LAN resources (VXI-11, HiSLIP).
- CANape is not supported. It uses a different DLL interface.
- This DLL is not a safety function. Keep the chamber controller's own temperature limits and
  interlocks active.

## Building

Windows, with Visual Studio 2019 or newer and CMake 3.16 or newer:

```
cmake -S . -B build -A x64
cmake --build build --config Release
cd build
ctest -C Release
```

Use `-A Win32` for the 32-bit DLL. The DLL links the C++ runtime statically, so the bench PC needs no
Visual C++ redistributable.

The core and its tests also build on Linux (`cmake -S . -B build && cmake --build build && cd build &&
ctest`). Simulator tests: `pip install pytest pyserial` and then `pytest sim`.

## Help test it

The most useful feedback right now is a first run on a real bench. Please open an issue with:

- CANoe or CANalyzer version, and whether the measurement runs 64-bit or 32-bit
- VISA vendor and version
- instrument type and interface (serial adapter, LAN, ...), without model-specific secrets
- what the Write window showed

Please leave out company-internal details and configurations.

## Licence

MIT, see [LICENSE](LICENSE). Maintained by Bug Zapper (https://www.bugzapper-testing.com/).

## Trademarks

CANoe, CANalyzer and CANape are trademarks of Vector Informatik GmbH. NI-VISA is a trademark of
National Instruments Corporation. Other names are trademarks of their owners. This project is
independent and not affiliated with, endorsed by or supported by any of them.
