import asyncio
from contextlib import contextmanager
import json
import os
from pathlib import Path
import signal
import socket
from struct import unpack_from
import subprocess
import sys
from time import monotonic, sleep, time_ns

from mcap.reader import make_reader
import pytest
from websockets.asyncio.client import connect


HOST = "127.0.0.1"


def free_port(kind=socket.SOCK_STREAM):
    with socket.socket(type=kind) as sock:
        sock.bind((HOST, 0))
        return sock.getsockname()[1]


@contextmanager
def visualizator(tmp_path, *options, sources, shutdown=signal.SIGTERM):
    ws = free_port()
    log = tmp_path / "visualizator.log"
    with log.open("wb") as output:
        process = subprocess.Popen(
            [sys.executable, "-B", "-m", "ducta_visualizator", "--ws-host", HOST, "--ws-port", str(ws), *options, *sources],
            cwd=Path(__file__).resolve().parent.parent,
            stdout=output,
            stderr=subprocess.STDOUT,
        )
        try:
            end = monotonic() + 10
            while "Visualizator is ready." not in log.read_text():
                assert process.poll() is None and monotonic() < end, log.read_text()
                sleep(0.02)
            yield ws
        finally:
            if process.poll() is None:
                if os.name == "nt":
                    process.terminate()
                else:
                    process.send_signal(shutdown)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
        assert process.returncode == 0, log.read_text()


async def receive_advertisement(view):
    while True:
        data = await view.recv()
        if isinstance(data, str):
            message = json.loads(data)
            if message["op"] == "advertise":
                return message["channels"][0]


async def receive_message(view):
    while True:
        message = await view.recv()
        if isinstance(message, bytes):
            return message


@pytest.mark.skipif(os.name == "nt", reason="This test sends a POSIX signal")
def test_udp_live_and_recording(tmp_path, golden):
    udp = free_port(socket.SOCK_DGRAM)
    path = tmp_path / "udp.mcap"

    async def exchange(ws):
        async with asyncio.timeout(10):
            async with connect(f"ws://{HOST}:{ws}", subprotocols=["foxglove.sdk.v1"]) as view:
                assert view.subprotocol == "foxglove.sdk.v1"
                with socket.socket(type=socket.SOCK_DGRAM) as device:
                    device.sendto(golden[:78], (HOST, udp))
                    channel = await receive_advertisement(view)
                    assert channel["topic"] == "/x"
                    assert channel["encoding"] == "cdr"
                    assert channel["schemaName"] == "test/msg/X"
                    await view.send(json.dumps({
                        "op": "subscribe", "subscriptions": [{"id": 12, "channelId": channel["id"]}],
                    }))
                    before = time_ns()
                    pending = asyncio.create_task(receive_message(view))
                    while not pending.done():
                        device.sendto(golden[78:], (HOST, udp))
                        await asyncio.wait([pending], timeout=0.05)
                    data = pending.result()
                    after = time_ns()
                    assert unpack_from("<BI", data) == (1, 12)
                    assert before <= unpack_from("<Q", data, 5)[0] <= after
                    assert data[13:] == golden[-8:]
                    return before, after

    with visualizator(tmp_path, "--mcap", str(path), sources=["--listen", f"udp:{HOST}:{udp}"]) as ws:
        before, after = asyncio.run(exchange(ws))
    check_recording(path, golden, before, after)


def check_recording(path, golden, before, after):
    with path.open("rb") as stream:
        reader = make_reader(stream)
        summary = reader.get_summary()
        assert summary.chunk_indexes
        records = list(reader.iter_messages())
    assert records
    for schema, channel, message in records:
        assert (schema.name, schema.encoding, schema.data) == ("test/msg/X", "ros2msg", b"int32 x\n")
        assert (channel.topic, channel.message_encoding) == ("/x", "cdr")
        assert message.data == golden[-8:]
        assert message.sequence == 7
        assert message.publish_time == 1_000_000
        assert before <= message.log_time <= after


@pytest.mark.skipif(os.name == "nt", reason="This test sends a POSIX signal")
def test_tcp_records_survive_split_reads(tmp_path, golden):
    path = tmp_path / "tcp.mcap"
    port = free_port()
    with visualizator(tmp_path, "--mcap", str(path), sources=["--listen", f"tcp:{HOST}:{port}"],
                shutdown=signal.SIGINT):
        before = time_ns()
        with socket.create_connection((HOST, port), timeout=10) as peer:
            peer.sendall(golden[:5])
            sleep(0.03)
            peer.sendall(golden[5:83])
            sleep(0.03)
            peer.sendall(golden[83:])
            peer.shutdown(socket.SHUT_WR)
            assert peer.recv(1) == b""
        after = time_ns()
    check_recording(path, golden, before, after)


@pytest.mark.skipif(os.name == "nt", reason="This test sends a POSIX signal")
def test_bad_tcp_record_closes_only_its_connection(tmp_path, golden):
    port = free_port()
    recordings = tmp_path / "recordings"
    with visualizator(tmp_path, "--mcap-dir", str(recordings), sources=["--listen", f"tcp:{HOST}:{port}"]):
        with socket.create_connection((HOST, port), timeout=10) as peer:
            peer.sendall(b"\x04" + bytes(8))
            assert peer.recv(1) == b""

        before = time_ns()
        with socket.create_connection((HOST, port), timeout=10) as peer:
            peer.sendall(golden)
            peer.shutdown(socket.SHUT_WR)
            assert peer.recv(1) == b""
        after = time_ns()

    path, = recordings.glob("*.mcap")
    check_recording(path, golden, before, after)
    assert "bad_record=1" in (tmp_path / "visualizator.log").read_text()


@pytest.mark.skipif(os.name == "nt", reason="This test sends a POSIX signal")
@pytest.mark.parametrize("protocol", ["udp", "tcp", "shm"])
def test_ducta_sender_records_cdr_and_both_times(tmp_path, golden, protocol):
    from uuid import uuid4

    sender = os.environ.get("DUCTA_VISUALIZATOR_TEST_SENDER")
    if sender is None:
        pytest.skip("Set DUCTA_VISUALIZATOR_TEST_SENDER to the VisualizatorSender executable")

    path = tmp_path / "ducta.mcap"
    if protocol == "shm":
        target = uuid4().hex[:16]
        source = ["--listen", f"shm:{target}"]
    else:
        kind = socket.SOCK_DGRAM if protocol == "udp" else socket.SOCK_STREAM
        target = str(free_port(kind))
        source = ["--listen", f"{protocol}:{HOST}:{target}"]

    with visualizator(tmp_path, "--mcap", str(path), sources=source):
        before = time_ns()
        subprocess.run([sender, protocol, target], check=True, timeout=10)
        after = time_ns()

    with path.open("rb") as stream:
        records = list(make_reader(stream).iter_messages())
    assert records
    for schema, channel, message in records:
        assert (schema.name, schema.encoding, schema.data) == ("test/msg/X", "ros2msg", b"int32 x\n")
        assert (channel.topic, channel.message_encoding) == ("/x", "cdr")
        assert message.data == golden[-8:]
        assert message.publish_time == (1000 + message.sequence * 20000) * 1000
        assert before <= message.log_time <= after


@pytest.mark.skipif(not sys.platform.startswith("linux"), reason="Serial sources require Linux")
def test_serial_records_survive_split_reads(tmp_path, golden):
    import pty
    import termios

    master, slave = pty.openpty()
    path = tmp_path / "serial.mcap"

    def wait_until(condition):
        end = monotonic() + 5
        while not condition():
            assert monotonic() < end
            sleep(0.01)

    try:
        with visualizator(tmp_path, "--mcap", str(path), "--stats-interval", "0.05",
                    sources=["--listen", f"serial:{os.ttyname(slave)}"]):
            wait_until(lambda: not termios.tcgetattr(slave)[3] & termios.ICANON)
            assert termios.tcgetattr(slave)[4:6] == [termios.B115200] * 2
            before = time_ns()
            os.write(master, golden[:13])
            sleep(0.03)
            os.write(master, golden[13:])
            wait_until(lambda: "messages=1" in (tmp_path / "visualizator.log").read_text())
            after = time_ns()
        check_recording(path, golden, before, after)
    finally:
        os.close(slave)
        os.close(master)
