"""Climatic chamber simulator for trying VisaExtension without hardware.

It speaks a made-up, SCPI-style command set, one command per line, LF (or CR LF) terminated:

    *IDN?              identification
    TEMP?              actual temperature in degC
    TEMP:SET <degC>    new setpoint (-80 to 200)
    TEMP:SET?          setpoint
    RAMP <degC/min>    ramp rate (0.1 to 100)
    RAMP?              ramp rate
    RUN 1|0            start or stop
    RUN?               1 while running
    STAT?              STOPPED, RAMPING or STABLE
    ERR?               oldest queued error, or 0,"No error"

Real chambers use their own command sets. Commands are not case sensitive. A command that fails
gives no reply and queues an error for ERR?.

Serves TCP on 127.0.0.1 (VISA resource TCPIP0::127.0.0.1::5025::SOCKET), or a serial port with
--serial (needs pyserial). Standard library only otherwise.
"""

import argparse
import os
import socketserver
import threading
import time

IDN = "VisaExtension,ChamberSim,0,0.1"
TEMP_RANGE = (-80.0, 200.0)
RAMP_RANGE = (0.1, 100.0)


class Chamber:
    """Chamber state. All methods are thread-safe; `clock` returns seconds."""

    def __init__(self, start_temp=23.0, ramp=5.0, clock=time.monotonic, drop_every=0):
        self.temp = start_temp
        self.setpoint = start_temp
        self.ramp = ramp  # degC per minute
        self.running = False
        self.errors = []
        self.clock = clock
        self.last = clock()
        self.drop_every = drop_every
        self.queries = 0
        self.lock = threading.Lock()

    def handle(self, line):
        """Returns the reply for one command line (without terminator), or None for no reply."""
        with self.lock:
            self._advance()
            text = line.strip()
            if not text:
                return None
            if text.endswith("?"):
                self.queries += 1
                if self.drop_every and self.queries % self.drop_every == 0:
                    return None
            header, _, arg = text.partition(" ")
            return self._execute(header.upper(), arg.strip())

    def _advance(self):
        now = self.clock()
        step = self.ramp / 60.0 * (now - self.last)
        self.last = now
        if not self.running or step <= 0:
            return
        diff = self.setpoint - self.temp
        if abs(diff) <= step:
            self.temp = self.setpoint
        else:
            self.temp += step if diff > 0 else -step

    def _execute(self, header, arg):
        if header == "*IDN?":
            return IDN
        if header == "TEMP?":
            return f"{self.temp:.2f}"
        if header == "TEMP:SET?":
            return f"{self.setpoint:.2f}"
        if header == "RAMP?":
            return f"{self.ramp:.2f}"
        if header == "RUN?":
            return "1" if self.running else "0"
        if header == "STAT?":
            if not self.running:
                return "STOPPED"
            return "STABLE" if self.temp == self.setpoint else "RAMPING"
        if header == "ERR?":
            return self.errors.pop(0) if self.errors else '0,"No error"'
        if header == "TEMP:SET":
            value = self._number(arg, TEMP_RANGE)
            if value is not None:
                self.setpoint = value
            return None
        if header == "RAMP":
            value = self._number(arg, RAMP_RANGE)
            if value is not None:
                self.ramp = value
            return None
        if header == "RUN":
            if arg in ("0", "1"):
                self.running = arg == "1"
            else:
                self.errors.append('-104,"Data type error"')
            return None
        self.errors.append('-113,"Undefined header"')
        return None

    def _number(self, arg, limits):
        try:
            value = float(arg)
        except ValueError:
            self.errors.append('-104,"Data type error"')
            return None
        if not limits[0] <= value <= limits[1]:
            self.errors.append('-222,"Data out of range"')
            return None
        return value


def serve_stream(chamber, readline, write, latency_ms=0):
    """Answers command lines until readline() returns b"" (connection closed)."""
    while True:
        raw = readline()
        if not raw:
            return
        reply = chamber.handle(raw.decode("ascii", "replace"))
        if reply is not None:
            if latency_ms:
                time.sleep(latency_ms / 1000)
            write(reply.encode("ascii") + b"\n")


class _TcpServer(socketserver.ThreadingTCPServer):
    # Quick restarts on Linux and macOS. Not on Windows, where it would let two simulators share a port.
    allow_reuse_address = os.name != "nt"
    daemon_threads = True


def make_tcp_server(chamber, port, latency_ms=0):
    """TCP server on 127.0.0.1; port 0 picks a free port (see server_address)."""

    class Handler(socketserver.StreamRequestHandler):
        def handle(self):
            serve_stream(chamber, self.rfile.readline, self.wfile.write, latency_ms)

    return _TcpServer(("127.0.0.1", port), Handler)


def serve_serial(chamber, port, baud, latency_ms=0):
    try:
        import serial
    except ImportError:
        raise SystemExit("--serial needs pyserial: pip install pyserial")
    with serial.Serial(port, baud) as s:
        serve_stream(chamber, s.readline, s.write, latency_ms)


def main(argv=None):
    p = argparse.ArgumentParser(description="Climatic chamber simulator (made-up SCPI-style commands).")
    p.add_argument("--port", type=int, default=5025, help="TCP port on 127.0.0.1 (default 5025)")
    p.add_argument("--serial", metavar="PORT", help="serve this serial port instead, e.g. COM5")
    p.add_argument("--baud", type=int, default=9600, help="serial baud rate (default 9600)")
    p.add_argument("--ramp", type=float, default=5.0, help="degC per minute (default 5)")
    p.add_argument("--start-temp", type=float, default=23.0, help="degC at start (default 23)")
    p.add_argument("--latency-ms", type=int, default=0, help="delay every reply by this many ms")
    p.add_argument("--drop-every", type=int, default=0, metavar="N",
                   help="ignore every Nth query, so the caller sees a timeout")
    args = p.parse_args(argv)

    chamber = Chamber(start_temp=args.start_temp, ramp=args.ramp, drop_every=args.drop_every)
    if args.serial:
        print(f"Chamber simulator on {args.serial} at {args.baud} baud")
        serve_serial(chamber, args.serial, args.baud, args.latency_ms)
        return
    server = make_tcp_server(chamber, args.port, args.latency_ms)
    print(f"Chamber simulator on TCPIP0::127.0.0.1::{server.server_address[1]}::SOCKET (Ctrl+C stops)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
