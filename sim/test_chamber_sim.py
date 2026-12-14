import os
import select
import socket
import sys
import threading
import time

import pytest

sys.path.insert(0, os.path.dirname(__file__))
import chamber_sim  # noqa: E402


class FakeClock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now


def test_idn_has_four_fields():
    reply = chamber_sim.Chamber().handle("*IDN?")
    assert len(reply.split(",")) == 4


def test_setpoint_round_trip():
    c = chamber_sim.Chamber()
    assert c.handle("TEMP:SET 85") is None
    assert c.handle("TEMP:SET?") == "85.00"
    assert c.handle("temp:set?") == "85.00"


def test_ramp_moves_only_while_running():
    clock = FakeClock()
    c = chamber_sim.Chamber(start_temp=23.0, ramp=6.0, clock=clock)
    c.handle("TEMP:SET 85")
    clock.now += 60
    assert c.handle("TEMP?") == "23.00"
    assert c.handle("RUN?") == "0"
    c.handle("RUN 1")
    assert c.handle("RUN?") == "1"
    clock.now += 60
    assert c.handle("TEMP?") == "29.00"
    assert c.handle("STAT?") == "RAMPING"
    clock.now += 3600
    assert c.handle("TEMP?") == "85.00"
    assert c.handle("STAT?") == "STABLE"
    c.handle("RUN 0")
    assert c.handle("STAT?") == "STOPPED"


def test_ramp_rate_is_settable():
    c = chamber_sim.Chamber()
    c.handle("RAMP 2.5")
    assert c.handle("RAMP?") == "2.50"


def test_drop_every_2_skips_second_query():
    c = chamber_sim.Chamber(drop_every=2)
    assert c.handle("TEMP?") is not None
    assert c.handle("TEMP?") is None
    assert c.handle("TEMP?") is not None


def test_unknown_command_is_reported_by_err():
    c = chamber_sim.Chamber()
    assert c.handle("FOO 1") is None
    assert c.handle("ERR?").startswith("-113,")
    assert c.handle("ERR?") == '0,"No error"'


def test_bad_values_are_reported_by_err():
    c = chamber_sim.Chamber()
    c.handle("TEMP:SET hot")
    assert c.handle("ERR?").startswith("-104,")
    c.handle("TEMP:SET 900")
    assert c.handle("ERR?").startswith("-222,")
    assert c.handle("TEMP:SET?") == "23.00"


def read_line(sock, timeout=2.0):
    data = b""
    sock.settimeout(timeout)
    while not data.endswith(b"\n"):
        chunk = sock.recv(256)
        if not chunk:
            break
        data += chunk
    return data


@pytest.fixture
def tcp_server():
    servers = []

    def start(chamber, latency_ms=0):
        server = chamber_sim.make_tcp_server(chamber, 0, latency_ms)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        servers.append(server)
        return server.server_address[1]

    yield start
    for server in servers:
        server.shutdown()
        server.server_close()


def test_tcp_answers_queries_with_lf(tcp_server):
    port = tcp_server(chamber_sim.Chamber())
    with socket.create_connection(("127.0.0.1", port)) as s:
        s.sendall(b"TEMP:SET 40\r\nTEMP:SET?\n")
        assert read_line(s) == b"40.00\n"


def test_tcp_latency_delays_reply(tcp_server):
    port = tcp_server(chamber_sim.Chamber(), latency_ms=150)
    with socket.create_connection(("127.0.0.1", port)) as s:
        t0 = time.monotonic()
        s.sendall(b"RUN?\n")
        assert read_line(s) == b"0\n"
        assert time.monotonic() - t0 >= 0.15


@pytest.mark.skipif(not hasattr(os, "openpty"), reason="needs a pseudo terminal")
def test_serial_port_answers_queries():
    pytest.importorskip("serial")
    import tty

    master, slave = os.openpty()
    tty.setraw(slave)
    name = os.ttyname(slave)
    threading.Thread(target=chamber_sim.serve_serial, args=(chamber_sim.Chamber(), name, 9600),
                     daemon=True).start()
    # Opening the port discards pending input, so repeat the query until the simulator answers.
    data = b""
    deadline = time.monotonic() + 5
    while not data.endswith(b"\n") and time.monotonic() < deadline:
        if not data:
            os.write(master, b"RUN?\n")
        ready, _, _ = select.select([master], [], [], 0.2)
        if ready:
            data += os.read(master, 64)
    assert data.splitlines()[0] == b"0"
