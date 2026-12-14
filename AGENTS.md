# Instructions for AI coding agents

This file is for AI assistants (for example GitHub Copilot in agent mode) that help an engineer set up
or use this repository. People should start with [README.md](README.md).

## What this repository is

A proof of concept of a CAPL DLL for CANoe and CANalyzer. It lets a CAPL script control a lab
instrument that VISA can reach, for example a temperature chamber on a USB-to-RS232 adapter, while the
same measurement drives the ECU. It also has example CAPL files and a Python chamber simulator.

- It has only been tested against a simulated VISA library. It has not been run in CANoe or CANalyzer
  yet, and no real chamber model has been tested. Never tell the engineer otherwise.
- It is not a safety function. Keep the chamber controller's own temperature limits and interlocks
  active.
- It is not affiliated with Vector Informatik or NI.

The person you are helping is most likely a test or electronics engineer, not a software developer.
Explain each step in plain words, give the exact command to run, and say what they should see.

## Rules for agents

1. **Ask before touching real hardware.** Never send a command to a real instrument, start a chamber
   or change a setpoint without the engineer's explicit go-ahead in this conversation. Use the
   simulator for every first test.
2. **You cannot run CANoe or CANalyzer.** The engineer starts the measurement. Ask them to paste what
   the Write window shows, and use the error table in the README to explain it.
3. **Keep company details out of the repository.** Do not commit or put in an issue the engineer's
   resource strings, IP addresses, chamber models, command sets or test configurations unless they ask
   you to. Edit local copies of the CAPL files instead.
4. **Do not weaken the limits.** Do not change chamber limits, remove the interlock advice or present
   the simulator's command set as a real chamber's.
5. **Do not change the DLL code** unless the engineer asks for a code change. Setup needs no compiling.

## Guided bench setup

Work through these steps in order and confirm each one with the engineer before the next. The full
explanation of every step is in the README section "Getting started (no compiling)".

1. **Check the PC.** Windows with CANoe or CANalyzer installed. Ask whether the measurement runs
   64-bit or 32-bit. Check for Python with `python --version`
   (needed only for the simulator).
2. **Get the DLLs without compiling.** Either the engineer downloads the artifacts `VisaExtension-x64`
   and `VisaExtension-Win32` from the latest successful CI run on `main` on the repository's Actions tab, or, if
   the GitHub CLI is installed and logged in, run:
   ```
   gh run list --repo Oktafku/visa-extension-for-capl --workflow CI --branch main --event push --status success --limit 1
   gh run download <run-id> --repo Oktafku/visa-extension-for-capl --name VisaExtension-x64 --dir bin\x64
   gh run download <run-id> --repo Oktafku/visa-extension-for-capl --name VisaExtension-Win32 --dir bin\Win32
   ```
   Take `<run-id>` from the first command.
   Check that `bin\x64\VisaExtension.dll` and `bin\Win32\VisaExtension.dll` exist. The DLLs are not
   signed; if the company only allows signed or self-built DLLs, follow "Building from source".
3. **Check for a VISA library.** With a VISA library installed, `visa64.dll` is usually in
   `C:\Windows\System32` and `visa32.dll` in `C:\Windows\SysWOW64`:
   ```
   powershell -Command "Test-Path C:\Windows\System32\visa64.dll; Test-Path C:\Windows\SysWOW64\visa32.dll"
   ```
   If the one matching the measurement is missing, the engineer installs a VISA library (for example
   NI-VISA, Keysight IO Libraries Suite or R&S VISA). Installing software is their decision.
4. **Start the simulator** in its own terminal: `python sim\chamber_sim.py`. It should print
   `Chamber simulator on TCPIP0::127.0.0.1::5025::SOCKET (Ctrl+C stops)`.
5. **Smoke test.** The engineer adds `capl\SmokeTest.can` as a node and starts the measurement. Success
   looks like `Smoke test passed: VisaExtension,ChamberSim,0,0.1`.
6. **Chamber example.** `capl\ChamberNode.can` as a second node, and in CANoe `capl\ChamberTest.can` as
   a test module. Restart the simulator with `--ramp 60` for a one-minute run.
7. **Move to the real instrument** only after steps 5 and 6 pass and the engineer says so:
   - Find serial ports: `powershell -Command "[System.IO.Ports.SerialPort]::GetPortNames()"`.
     `COM3` becomes the resource string `ASRL3::INSTR`.
   - Take baud rate, parity, terminator and commands from the controller's manual, which the engineer
     provides. Never guess a command set for a real chamber.
   - Put them into local copies of `SmokeTest.can` (`gResource`, `gOptions`) and `ChamberNode.can`.

## When something goes wrong

1. **Find the cause with the engineer first.** Use what the Write window shows and the error table in
   the README section "When something goes wrong". Check the resource string, the port settings and
   terminator, that the VISA library matches the measurement (64-bit or 32-bit), and that no other
   program has the port open.
2. **Help from the maintainer.** If the engineer wants help, they can email Bug Zapper at
   info@bugzapper-testing.com. Do not send emails yourself.
3. **Report problems in this repository as GitHub issues.** If the problem looks like a bug or a gap in
   the DLL, the CAPL files, the simulator or the documentation, help the engineer open an issue at
   https://github.com/Oktafku/visa-extension-for-capl/issues, also when they fix it locally. That way
   the maintainer can track it and fix it at the source for everyone. Draft the issue text and let the
   engineer review and submit it; never post it without their OK. Include:
   - CANoe or CANalyzer version, and whether the measurement runs 64-bit or 32-bit
   - VISA vendor and version, and the interface (serial adapter, LAN, ...)
   - what they did, what the Write window showed, and the error code
   - any local fix, as a short description or a patch, if their employer allows sharing it
   Issues are public. Leave out company names, people's names, internal configurations, IP addresses,
   instrument serial numbers (USB resource strings contain them) and model-specific secrets.
4. **Local fixes.** Keep a local fix small and describe it in the issue. If the engineer wants and may
   share the code, help them open a pull request from a fork, so the fix lands in the repository and
   not only on one bench.

## Repository map

| Path | What it is |
|---|---|
| `capl/VisaExtension.cin` | CAPL include: declares the DLL functions, return codes and the `#pragma library` paths |
| `capl/VisaTestHelpers.cin` | Helper for test modules (`visaQueryWait`); include it instead of `VisaExtension.cin` |
| `capl/SmokeTest.can` | First connection test |
| `capl/ChamberNode.can`, `capl/ChamberTest.can` | Chamber node with system variables, and a test module |
| `sim/chamber_sim.py` | Chamber simulator (LAN or serial) |
| `src/core/` | C++ core: options, VISA loader, sessions and worker threads |
| `src/capl/` | CAPL DLL function table |
| `tests/` | C++ unit tests against a fake VISA library |
| `docs/design.md` | Design and the reasons behind it |

## For code changes

- Build and test on Windows: `cmake -S . -B build -A x64`, `cmake --build build --config Release`,
  then `ctest -C Release` in `build`. Use `-A Win32` for 32-bit. On Linux the core and tests build with
  `cmake -S . -B build && cmake --build build && cd build && ctest`.
- Simulator tests: `pip install pytest pyserial`, then `pytest sim`.
- CAPL callbacks must never be called from the DLL's worker threads. CAPL polls results from a timer.
- Keep README.md and docs/design.md in step with any behaviour change, and keep the limits honest.
