# VisaExtension for CANoe and CANalyzer

Drive a climatic chamber, power supply or other lab instrument from the same CAPL test script that
drives your ECU, so both run in one timeline and the readings land in one log next to the bus traffic.

**Status: proof of concept.** The DLL and the CAPL files have not been run in CANoe or CANalyzer yet.
The C++ core has automated tests, and they run only against a simulated VISA library on Linux and
Windows CI. If you try it on a bench, please [tell us how it went](#help-test-it).

This is not a safety function. Keep the chamber controller's own temperature limits and interlocks
active.

This project is independent and not affiliated with Vector Informatik or NI. See
[Trademarks](#trademarks).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/bench-diagram-dark.svg">
  <img src="docs/bench-diagram.svg" alt="Bench layout: a PC runs CANoe or CANalyzer with one CAPL script. Through this DLL and the VISA library it reaches a USB-RS232 adapter and the climatic chamber; through a Vector network interface it reaches the ECU over CAN.">
</picture>

## The bench problem

On some test benches the ECU and the instruments are driven from different places. CANoe or CANalyzer
drives the ECU through a Vector network interface. The temperature chamber runs from its own panel or
a separate script. Then the two halves of the test do not share a timeline, and the chamber
readings are not in the same log as the bus traffic. Someone has to line them up afterwards.

With this DLL the chamber is driven from the same CAPL program. A test can set 85 degC, wait for a
fresh reading within 1 degC, and then run the ECU checks, all in one test module and one measurement.

## What you get

- `VisaExtension.dll`, in a 64-bit and a 32-bit build. It adds CAPL functions to open an instrument,
  send commands and read replies.
- No CAPL call waits for the instrument. Each instrument connection has its own background thread in
  the DLL. Your script hands over a command and picks up the answer later, for example from a timer, so
  a slow serial reply never stalls the measurement.
- Watches: the DLL can repeat a query in the background (for example `TEMP?` once a second) and your
  script reads the latest value whenever it likes.
- Ready-made CAPL files:
  - `capl/VisaExtension.cin`: include file that links the DLL and defines the return codes.
  - `capl/SmokeTest.can`: first check. Prints the DLL version and the instrument's `*IDN?` reply.
  - `capl/ChamberNode.can`: mirrors the chamber in system variables (`Chamber::TempActual`,
    `Chamber::TempSetpoint` and more), so test modules and panels need no VISA code at all.
  - `capl/ChamberTest.can`: example test module that sets 85 degC and waits for a fresh reading within
    1 degC (CANoe only, since CANalyzer has no test modules).
  - `capl/VisaTestHelpers.cin`: `visaQueryWait()`, a "send and wait for the answer" call for test
    modules.
- `sim/chamber_sim.py`: a chamber simulator, so you can try everything without hardware.

The DLL uses whatever VISA library is installed on the PC (`visa64.dll` or `visa32.dll`), so it is not
tied to one VISA vendor. It contains no Vector or NI files. So far it has only been tested against a
simulated VISA library.

### Do you need it?

If your instrument is on a serial port and you use CANoe, CAPL's own RS232 functions may be all you
need. This DLL is for the cases where you want VISA: one set of functions and the same resource names
for serial, LAN and other interfaces, plus calls that never wait for the instrument.

## Getting started (no compiling)

You need a Windows PC with CANoe or CANalyzer. The steps below use the simulator, so no chamber is
needed for the first run. Building from source is only needed if you want to change the code (see
[Building from source](#building-from-source)).

1. **Get the CAPL files.** On the repository's GitHub page, use **Code > Download ZIP** and unpack it,
   or clone the repository. You need the `capl` and `sim` folders.

2. **Download the prebuilt DLLs.** Open the repository's **Actions** tab, pick the latest successful
   **CI** run on `main` and download the artifacts `VisaExtension-x64` and `VisaExtension-Win32`
   (you need to be logged in to GitHub). If the project has a release, you can take the DLLs from the release instead.
   The DLLs are not signed. If your company PC only allows signed DLLs, build them yourself.

3. **Put the DLLs where the CAPL files expect them.** Unpack them into `bin\x64\` and `bin\Win32\`
   next to the `capl` folder:

   ```
   visa-extension-for-capl\
     bin\
       x64\VisaExtension.dll      (64-bit)
       Win32\VisaExtension.dll    (32-bit)
     capl\
       VisaExtension.cin
       SmokeTest.can
       ...
     sim\
       chamber_sim.py
   ```

   You do not write the `#pragma library` line yourself. `VisaExtension.cin` already contains it and
   picks the 64-bit DLL when the measurement runs in a 64-bit kernel:

   ```c
   #if X64
     #pragma library("..\bin\x64\VisaExtension.dll")
   #else
     #pragma library("..\bin\Win32\VisaExtension.dll")
   #endif
   ```

   If you keep the DLLs somewhere else, change these two paths. The DLL links the C++ runtime
   statically, so the bench PC needs no Visual C++ redistributable.

4. **Install a VISA library** if the PC does not have one yet, for example NI-VISA, Keysight IO
   Libraries Suite or R&S VISA. The DLL is not tied to one vendor; it needs `visa64.dll` (64-bit
   measurement) or `visa32.dll` (32-bit measurement).

5. **Start the simulator.** See [Trying it without a chamber](#trying-it-without-a-chamber) for
   installing Python. In a command prompt in the project folder:

   ```
   python sim\chamber_sim.py
   ```

   It prints `Chamber simulator on TCPIP0::127.0.0.1::5025::SOCKET (Ctrl+C stops)`. Leave the window
   open.

6. **Run the smoke test.** Add `capl\SmokeTest.can` as a simulation node in CANoe, or as a program node
   in CANalyzer, and start the measurement. The Write window should show the DLL version and then:

   ```
   Smoke test passed: VisaExtension,ChamberSim,0,0.1
   ```

   If it shows `Smoke test failed (code): text` instead, see [When something goes wrong](#when-something-goes-wrong).

7. **Try the chamber example.** Add `capl\ChamberNode.can` as a second node. In CANoe, also add a test
   module with `capl\ChamberTest.can`. Restart the simulator with `--ramp 60` so the 85 degC test takes
   about a minute instead of about 12 minutes at the default 5 degC per minute:

   ```
   python sim\chamber_sim.py --ramp 60
   ```

### Setting up with an AI assistant

If you use GitHub Copilot in VS Code, clone the repository, open the folder, switch Copilot Chat to
agent mode and type `/setup-bench`. This asks the assistant to follow [AGENTS.md](AGENTS.md): check the
PC, fetch the DLLs, start the simulator and walk you through the smoke test one step at a time. Other
assistants that read `AGENTS.md` can be asked "Help me set up this repository on my bench".

AGENTS.md asks assistants not to send anything to a real instrument without your go-ahead, but an
assistant can misread or ignore it. Read each command before you let it run. You still start the
measurement yourself, and you stay responsible for what runs on your bench.

### Moving to a real chamber or instrument

1. **Find the resource string.** VISA names every connection with a resource string:

   | Connection | Resource string |
   |---|---|
   | Serial port COM3 (for example a USB-to-RS232 adapter) | `ASRL3::INSTR` |
   | Raw TCP socket, for example port 5025 on 192.168.0.10 | `TCPIP0::192.168.0.10::5025::SOCKET` |
   | The simulator on the same PC | `TCPIP0::127.0.0.1::5025::SOCKET` |

   For a USB-to-RS232 adapter, find its COM number in the Windows Device Manager under
   **Ports (COM & LPT)**; `COM3` becomes `ASRL3::INSTR`. The configuration tool that comes with your
   VISA library can also list the resources it sees.

2. **Set the port settings** from the chamber controller's manual in the options string, for example
   `"baud=9600;term=CRLF"`. All keys are listed under [Connection options](#connection-options).

3. **Point the smoke test at it.** At the top of `SmokeTest.can`, change `gResource` and `gOptions`, then
   run it. SCPI instruments answer `*IDN?`; if yours does not, change that query to one from its manual.

4. **Adapt the chamber node.** At the top of `ChamberNode.can`, change the resource, the options and
   the commands (`TEMP?`, `TEMP:SET %.2f`, `RUN %d` and so on) to match your controller's manual. The
   simulator's commands are made up, and no real chamber model has been tested yet.

## Using it in your own CAPL

Add the include file to your program (in a test module, include `VisaTestHelpers.cin` instead; it
includes `VisaExtension.cin` for you):

```c
includes
{
  #include "VisaExtension.cin"
}
```

The pattern is always the same: open the instrument once, hand over commands, and pick up answers from
a timer. Nothing your script calls waits for the instrument.

### Common bench tasks

| You want to | Call | Notes |
|---|---|---|
| Connect to the chamber | `h = visaOpen("ASRL3::INSTR", "baud=9600;term=CRLF")` | Returns a handle (1 to 8) at once. The connection opens in the background |
| Check the connection is up | `visaState(h)` | 0 still opening, 1 ready, negative if it failed |
| Send a setpoint the chamber does not answer | `visaWrite(h, "TEMP:SET 85")` | Use `visaQuery` instead if the chamber replies, for example with `OK` (see [Late answers](#late-answers-and-timeouts)) |
| Read the temperature once | `job = visaQuery(h, "TEMP?")`, then `visaResultText(h, job, reply)` from a timer | `visaResultText` returns 0 while waiting, 1 when the reply is copied |
| Read and wait, in a test module | `visaQueryWait(h, "TEMP?", reply, 2000)` | From `VisaTestHelpers.cin`. The rest of the simulation keeps running while it waits |
| Watch the temperature every second | `w = visaWatch(h, "TEMP?", 1000)`, then `visaWatchText(h, w, reply)` | The DLL asks in the background; you read the latest reply any time |
| Check a reading is fresh | `visaWatchAge(h, w)` | Milliseconds since the latest good reading |
| Turn the reply into a number | `visaField(reply, 0, temp)` | Returns 1 if field 0 is a number. Splits at commas, semicolons and spaces |
| Read a second line of a reply | `visaRead(h)` | Reads one reply without sending anything. Queue it right after its `visaQuery` |
| See what went wrong | `visaErrorText(h, text)` | Use `h = 0` for errors from `visaOpen` |
| Send the final stop and disconnect | `visaWrite(h, "RUN 0")`, then `visaClose(h)` | Queued writes are still sent before the close |
| Close everything at the end | `visaCloseAll(500)` in `on stopMeasurement` | Waits up to 500 ms for the connections to close |

`visaField` always reads `.` as the decimal point, whatever the Windows locale.

### Example: log the chamber temperature

This node watches the temperature and writes each new reading to the Write window.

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

`visaWatchText` returns a reading number (1, 2, 3, ...), so comparing it with the last one tells you
whether a new reading has arrived.

### The chamber node and system variables

If you would rather not put VISA calls in your tests, run `ChamberNode.can` and use its system
variables. They are defined when the measurement starts, so no `.vsysvar` file is needed.

| System variable | Meaning |
|---|---|
| `Chamber::TempActual` | Latest temperature reading |
| `Chamber::TempSetpoint` | Write a new value here to send it to the chamber |
| `Chamber::RunRequest` | Write 1 to start, 0 to stop; the node sends it and sets -1 again |
| `Chamber::Running` | 1 while the chamber reports that it runs |
| `Chamber::ReadingAgeMs` | Age of the latest temperature reading in ms. Stays -1 until the node is connected, has read the chamber's own setpoint and has a first reading. Wait for it to be 0 or more before writing `TempSetpoint` |
| `Chamber::Status` | Latest status reply, as text |
| `Chamber::Error` | Latest error text (empty while readings arrive) |

`ChamberTest.can` shows the full sequence: wait for the first reading, set 85 degC, start the chamber,
wait until a reading no older than 5 s is within 1 degC (up to 30 min), then a marked place for the ECU
checks. The chamber node is timer-driven, so it also runs in a CANalyzer program node; only the test
module needs CANoe.

### When something goes wrong

All functions return a negative number on failure:

| Code | Meaning | First thing to check |
|---|---|---|
| -1 | Bad handle | The handle came from a failed or closed `visaOpen` |
| -2 | Not ready | The connection is still opening; wait for `visaState(h) == 1` |
| -3 | Queue or watch table full | Too many commands queued, or more than 16 watches |
| -4 | Unknown or expired job | The job id passed to `visaResult` is wrong or its answer is no longer stored |
| -5 | Timeout | Port settings, cable, terminator (`term`), or the instrument is slower than `timeout` |
| -6 | VISA error | Details from `visaErrorText`; check the resource string and that no other program has the port open |
| -7 | VISA not installed | Install a VISA library that matches the measurement (64-bit or 32-bit) |
| -8 | No free session | More than 8 connections open |
| -9 | Bad argument | Check the values passed, for example the options string |
| -10 | Closed | The connection was closed |

The return codes are also defined as constants in `VisaExtension.cin` (`VISA_ERR_TIMEOUT` and so on).

## Connection options

The second argument of `visaOpen` is a list of `key=value` pairs separated by `;`, for example
`"baud=19200;parity=even;term=CRLF;timeout=3000"`. Keys and values are not case sensitive.

| Key | Values | Default |
|---|---|---|
| `baud` | bits per second | 9600 |
| `databits` | 5 to 8 | 8 |
| `parity` | `none`, `odd`, `even` | `none` |
| `stopbits` | `1`, `1.5`, `2` | `1` |
| `flow` | `none`, `xonxoff`, `rtscts` | `none` |
| `term` | `CR`, `LF`, `CRLF`, `none` or one byte as `0xNN`; added to the end of every command | `LF` |
| `readterm` | `CR`, `LF`, `none` or `0xNN`; a reply ends at this byte (with `none`, at the timeout) | last byte of `term` |
| `timeout` | ms per read or write | 2000 |

The serial settings apply only to serial (`ASRL`) resources. Trailing CR and LF are removed from
replies.

## Trying it without a chamber

`sim/chamber_sim.py` is a small program that pretends to be a climatic chamber. It answers like an
instrument on a LAN port, or on a serial port if you ask it to. Its command set is made up for testing;
real chambers use their own.

### Running it if you rarely use Python

1. Install Python 3 from python.org. On Windows, tick **Add python.exe to PATH** in the installer.
2. Open a command prompt (`cmd`) and go to the project folder, for example
   `cd C:\work\visa-extension-for-capl`.
3. Start the simulator: `python sim\chamber_sim.py`. It needs nothing else for the LAN mode.
4. Leave the window open while the measurement runs. Press Ctrl+C to stop it.

### What it does

- It listens on `TCPIP0::127.0.0.1::5025::SOCKET`, which is the resource string the example CAPL files
  use.
- The temperature starts at 23 degC and moves toward the setpoint at the ramp rate (default 5 degC per
  minute) while the chamber is running.
- Commands, one per line: `*IDN?`, `TEMP?`, `TEMP:SET <degC>`, `TEMP:SET?`, `RAMP <degC per min>`,
  `RAMP?`, `RUN 1|0`, `RUN?`, `STAT?` (`STOPPED`, `RAMPING` or `STABLE`) and `ERR?`. Setpoints from
  -80 to 200 degC are accepted. A command that fails gives no reply and queues an error for `ERR?`.

### Options

```
python sim\chamber_sim.py [--port 5025] [--serial COM5 --baud 9600] [--ramp 5] [--start-temp 23]
                          [--latency-ms N] [--drop-every N]
```

| Option | What it does |
|---|---|
| `--ramp 60` | Ramp at 60 degC per minute, so the 85 degC example finishes in about a minute |
| `--start-temp 23` | Starting temperature in degC |
| `--port 5025` | TCP port on 127.0.0.1 |
| `--serial COM5 --baud 9600` | Answer on a serial port instead. Needs `pip install pyserial`. A virtual null-modem pair lets CANoe and the simulator share one PC |
| `--latency-ms N` | Delay every reply by N ms, to see how your script handles a slow chamber |
| `--drop-every N` | Ignore every Nth query, so your script sees a timeout |

## Late answers and timeouts

Serial instruments sometimes answer after the timeout. This is how the DLL deals with that, and where
it stops:

- On serial ports and raw TCP sockets, the DLL throws away any input that is already waiting before
  each command.
- After a timeout it first waits until the line has been quiet for up to 1 s (or the timeout, if
  shorter).
- A late answer that arrives before the next command is sent is dropped. One that arrives later can
  still be taken as the reply to the next command. So set `timeout` longer than the instrument's
  slowest answer.
- Send commands that the instrument answers (for example a chamber that answers a new setpoint with
  `OK`) with `visaQuery`, not `visaWrite`, so the answer is not left on the line.
- For replies over several lines, queue the `visaRead` calls right after their `visaQuery`.
- This handling works only on serial ports and raw TCP sockets (`::SOCKET`), not on GPIB, USB or other
  LAN resources (VXI-11, HiSLIP).

## How it works

- One background thread per connection does all VISA calls. CAPL calls only hand over jobs or copy
  finished results, so the measurement never waits on serial I/O.
- Fixed tables: 8 sessions, 32 queued jobs and 32 remembered results per session, 16 watches per
  session, replies up to 1023 characters. Apart from the first call, which creates the session table,
  and `visaOpen`, which starts a thread, CAPL calls do not allocate memory.
- `visaClose` and `visaCloseAll` still send writes that were queued before the close, for example a
  final stop command. Queued queries are skipped.
- The DLL never calls into CAPL from its threads. CAPL polls, for example from a timer.
- Watch readings are timed when the DLL receives them. `visaWatchAge` gives their age, so CAPL can
  compute when a reading was taken.
- The DLL loads `visa64.dll` (64-bit) or `visa32.dll` (32-bit) when the first session opens. To use a
  different VISA library, set the environment variable `VX_VISA_LIBRARY` to its full path before
  starting CANoe.
- On the first `visaOpen` the DLL pins itself in memory until CANoe exits, so a background thread can
  never run inside an unloaded DLL. To replace the DLL file, close CANoe first.

Design notes and the reasoning behind them are in [docs/design.md](docs/design.md).

## Limits of this proof of concept

- Not yet run in CANoe or CANalyzer. Only tested against a simulated VISA library.
- The DLLs from CI are unsigned. If your PC only allows signed DLLs, build them yourself.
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

## Help test it

The most useful feedback right now is a first run on a real bench. Please open an issue with:

- CANoe or CANalyzer version, and whether the measurement runs 64-bit or 32-bit
- VISA vendor and version
- instrument type and interface (serial adapter, LAN, ...), without model-specific secrets
- what the Write window showed

Please leave out company-internal details and configurations.

## Building from source

For developers who want to change the code, or for PCs that only allow DLLs you build yourself.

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

## Licence

MIT, see [LICENSE](LICENSE).

Maintained by Bug Zapper.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/bugzapper-logo-dark.svg">
  <img src="docs/bugzapper-logo.svg" alt="Bug Zapper" width="140">
</picture>

## Trademarks

CANoe, CANalyzer and CANape are trademarks of Vector Informatik GmbH. NI-VISA is a trademark of
National Instruments Corporation. Other names are trademarks of their owners. This project is
independent and not affiliated with, endorsed by or supported by any of them. It is written for use
with CANoe and CANalyzer and with VISA libraries such as NI-VISA.
