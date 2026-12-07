import argparse
import asyncio
from contextlib import ExitStack
from datetime import datetime, timezone
import logging
import math
from pathlib import Path
import signal
import sys

from .channels import Channels
from .sinks import LiveSink, McapSink
from .sources import SocketSources


LOG = logging.getLogger(__name__)


def port_number(text):
    try:
        port = int(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError("The port must be an integer") from error
    if not 1 <= port <= 65535:
        raise argparse.ArgumentTypeError("The port must be in the range 1 to 65535")
    return port


def endpoint(text):
    host, separator, port = text.rpartition(":")
    if not separator or not host:
        raise argparse.ArgumentTypeError("Use HOST:PORT")
    return host.removeprefix("[").removesuffix("]"), port_number(port)


def interval(text):
    try:
        seconds = float(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError("The interval must be a positive number") from error
    if not math.isfinite(seconds) or seconds <= 0:
        raise argparse.ArgumentTypeError("The interval must be a positive number")
    return seconds


def shm_name(text):
    if not text or any(character in text for character in "/\\\0"):
        raise argparse.ArgumentTypeError("Use a valid shared memory segment name")
    return text


def serial_address(address):
    if not sys.platform.startswith("linux"):
        raise argparse.ArgumentTypeError("Serial sources require Linux")
    import termios

    device, separator, baud = address.rpartition(":")
    if not separator:
        device, baud = address, "115200"
    if not device or "\0" in device:
        raise argparse.ArgumentTypeError("Use DEVICE[:BAUD]")
    speed = getattr(termios, "B" + baud, None) if baud.isascii() and baud.isdecimal() else None
    if speed is None or speed == termios.B0:
        raise argparse.ArgumentTypeError("Use a supported serial baud rate")
    return device, speed


def listen_address(text):
    protocol, _, address = text.partition(":")
    if protocol in ("udp", "tcp"):
        return protocol, endpoint(address)
    if protocol == "shm":
        return protocol, shm_name(address)
    if protocol == "serial":
        return protocol, serial_address(address)
    raise argparse.ArgumentTypeError("Use udp, tcp, shm, or serial")


def arguments():
    parser = argparse.ArgumentParser(description="Show and record the MCAP records from ducta.")
    parser.add_argument(
        "--listen", type=listen_address, action="append", default=[], metavar="ADDRESS",
        help="Use udp:HOST:PORT, tcp:HOST:PORT, shm:NAME, or serial:DEVICE[:BAUD].",
    )
    parser.add_argument("--ws-host", default="0.0.0.0")
    parser.add_argument("--ws-port", type=port_number, default=8765)
    recording = parser.add_mutually_exclusive_group()
    recording.add_argument("--mcap", type=Path)
    recording.add_argument("--mcap-dir", type=Path)
    parser.add_argument("--name", default="ducta-visualizator")
    parser.add_argument("--stats-interval", type=interval, default=10)
    args = parser.parse_args()
    if not args.listen:
        parser.error("Set at least one source.")
    return args


def add_sinks(args, cleanup):
    started = datetime.now(timezone.utc)
    live = LiveSink(args.name, args.ws_host, args.ws_port)
    cleanup.callback(live.close)
    sinks = [live]

    path = args.mcap
    if args.mcap_dir is not None:
        args.mcap_dir.mkdir(parents=True, exist_ok=True)
        path = args.mcap_dir / f"{started:%Y%m%dT%H%M%S.%fZ}.mcap"
    if path is not None:
        output = cleanup.enter_context(path.open("wb"))
        mcap = McapSink(output)
        cleanup.callback(mcap.close)
        sinks.append(mcap)
    return sinks


async def run(args):
    loop = asyncio.get_running_loop()
    stop = asyncio.Event()

    def stop_on_signal(_signal, _frame):
        loop.call_soon_threadsafe(stop.set)

    with ExitStack() as cleanup:
        for value in (signal.SIGINT, signal.SIGTERM):
            previous = signal.signal(value, stop_on_signal)
            cleanup.callback(signal.signal, value, previous)

        channels = Channels(add_sinks(args, cleanup))
        sources = SocketSources(channels)
        try:
            await sources.start(args.listen)
            LOG.info("Visualizator is ready.")
            while not stop.is_set():
                try:
                    await asyncio.wait_for(stop.wait(), args.stats_interval)
                except TimeoutError:
                    channels.report_statistics()
        finally:
            await sources.close()
            channels.report_statistics()


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    asyncio.run(run(arguments()))


if __name__ == "__main__":
    main()
