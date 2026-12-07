import asyncio
import logging
import os
from time import time_ns

from .records import BadRecord, StreamParser
from .shm import ShmRing


LOG = logging.getLogger(__name__)


def address_name(address):
    host, port = address[:2]
    return f"[{host}]:{port}" if ":" in host else f"{host}:{port}"


class UdpSource(asyncio.DatagramProtocol):
    def __init__(self, channels):
        self.channels = channels
        self.peers = {}

    def datagram_received(self, data, address):
        received = time_ns()
        source = self.peers.get(address)
        if source is None:
            source = self.channels.new_source(address_name(address))
            self.peers[address] = source
        self.channels.packet(source, data, received)

    def error_received(self, error):
        LOG.warning("UDP socket error. %s", error)


async def read_stream(channels, reader, writer):
    source = channels.new_source(address_name(writer.get_extra_info("peername")))
    parser = StreamParser()
    try:
        while data := await reader.read(65536):
            channels.receive(source, parser.feed(data), time_ns())
        parser.finish()
    except BadRecord as error:
        channels.bad_record(source, error)
    except OSError as error:
        LOG.warning("TCP connection %s closed. %s", source.name, error)
    finally:
        source.closed = True
        writer.close()
        try:
            await writer.wait_closed()
        except OSError:
            pass


async def read_shm(channels, name):
    loop = asyncio.get_running_loop()
    source = channels.new_source(name)
    ring = ShmRing(name)
    next_probe = 0
    session = 0
    try:
        while True:
            now = loop.time()
            if now >= next_probe:
                next_probe = now + 1
                try:
                    ring.probe()
                except OSError as error:
                    LOG.warning("Cannot open SHM source %s. %s", name, error)

            previous_losses = ring.losses
            for _ in range(64):
                packet = ring.read()
                if session != ring.session:
                    session = ring.session
                    source.schemas.clear()
                    source.channels.clear()
                    source.published.clear()
                if packet is None:
                    break
                channels.packet(source, packet, time_ns())
            if ring.losses != previous_losses:
                source.shm_loss += ring.losses - previous_losses
                LOG.warning("The SHM reader lost data in %s.", name)
            await asyncio.sleep(0.005)
    finally:
        ring.close()


async def read_serial(channels, device, speed):
    import termios
    import tty

    while True:
        fd = None
        source = None
        try:
            fd = os.open(device, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
            settings = termios.tcgetattr(fd)
            tty.cfmakeraw(settings)
            settings[2] = (settings[2] | termios.CLOCAL | termios.CREAD) & ~(termios.CRTSCTS | termios.CSTOPB)
            settings[4] = speed
            settings[5] = speed
            termios.tcsetattr(fd, termios.TCSANOW, settings)
            source = channels.new_source(device)
            parser = StreamParser()
            while True:
                try:
                    data = os.read(fd, 65536)
                except BlockingIOError:
                    await asyncio.sleep(0.005)
                    continue
                if not data:
                    parser.finish()
                    break
                channels.receive(source, parser.feed(data), time_ns())
                await asyncio.sleep(0)
        except BadRecord as error:
            channels.bad_record(source, error)
        except (OSError, termios.error) as error:
            LOG.debug("Cannot read serial source %s. %s", device, error)
        finally:
            if fd is not None:
                os.close(fd)
            if source is not None:
                source.closed = True
        await asyncio.sleep(1)


class SocketSources:
    def __init__(self, channels):
        self.channels = channels
        self.udp = []
        self.servers = []
        self.tasks = set()

    def task(self, coroutine):
        task = asyncio.create_task(coroutine)
        self.tasks.add(task)
        task.add_done_callback(self.tasks.discard)

    async def start(self, sources):
        loop = asyncio.get_running_loop()
        for protocol, address in dict.fromkeys(sources):
            try:
                if protocol == "udp":
                    transport, _ = await loop.create_datagram_endpoint(
                        lambda: UdpSource(self.channels), local_addr=address
                    )
                    self.udp.append(transport)
                elif protocol == "tcp":
                    self.servers.append(await asyncio.start_server(self.accept, *address))
                elif protocol == "shm":
                    self.task(read_shm(self.channels, address))
                elif protocol == "serial":
                    self.task(read_serial(self.channels, *address))
            except OSError as error:
                LOG.error("Cannot open source %s. %s", address_name(address), error)

    def accept(self, reader, writer):
        self.task(read_stream(self.channels, reader, writer))

    async def close(self):
        for transport in self.udp:
            transport.close()
        for server in self.servers:
            server.close()
        tasks = list(self.tasks)
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
        for server in self.servers:
            await server.wait_closed()
