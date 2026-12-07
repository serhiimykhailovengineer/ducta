# Visualizator

Visualizator reads MCAP records from ducta and shows the data in Lichtblick 1.22.0 or later. It can also record
the data to an MCAP file. In Lichtblick, open a Foxglove WebSocket connection to
`ws://localhost:8765`.

## Start Visualizator

Use Python 3.13 or later. From this directory, install the packages and start Visualizator.

```sh
python -m pip install .
ducta_visualizator --mcap-dir recordings --listen udp:0.0.0.0:14560
```

Set at least one source with `--listen ADDRESS`. You can repeat `--listen`.
You can also use `python -m ducta_visualizator` to start Visualizator.

- `udp:HOST:PORT` receives UDP datagrams.
- `tcp:HOST:PORT` accepts TCP connections.
- `shm:NAME` reads a shared memory segment.
- `serial:DEVICE[:BAUD]` reads MCAP records from a Linux serial device. The default baud rate
  is 115200. For example, use `--listen serial:/dev/ttyUSB0:115200`.
- Set `--ws-host` and `--ws-port` to change the WebSocket address. The defaults are
  `0.0.0.0` and `8765`.
- Use `--mcap PATH` to record to a given file. Use `--mcap-dir DIR` to make a file with the
  start time in its name.
- Use `--name` to change the server name. Use `--stats-interval` to change the time between
  statistics reports. The default interval is 10 seconds.

MCAP `log_time` is the receive time on the computer that runs Visualizator. MCAP `publish_time`
is the frame time on the device. Stop with Ctrl+C or SIGTERM to close the file.

## Docker

Build the image from the root of the ducta repository.

```sh
docker build -f tools/visualizator/Dockerfile -t ducta-visualizator .
mkdir -p recordings
```

On Linux, use the host network to receive data from the device. Use the host IPC namespace
to read shared memory from a program on the host.

```sh
docker run --network host --ipc host -v "$PWD/recordings:/recordings" ducta-visualizator \
  --mcap-dir /recordings --listen udp:0.0.0.0:14560 --listen shm:telemetry
```

To use a serial device in Docker on Linux, pass it with `--device /dev/ttyUSB0`. Give the
container user access to the device and set `--listen serial:/dev/ttyUSB0`.

On macOS and Windows, Docker runs in a virtual machine. Run Visualizator on the host to use
shared memory from a program on the host. For UDP or TCP, publish the ports.

```sh
docker run -p 8765:8765 -p 14560:14560/udp -v "$PWD/recordings:/recordings" ducta-visualizator \
  --mcap-dir /recordings --listen udp:0.0.0.0:14560
```

Give the container user write access to the mounted recording directory, or use
`--user "$(id -u):$(id -g)"` on Linux and macOS. On Linux, use the same user ID for the
container and the shared memory writer.

## Tests

From the root of the repository, build and run the test image. The tests use the stream that
the ducta MCAP packer test writes to `tests/data/mcap_stream.bin`.

```sh
docker build -f tools/visualizator/Dockerfile --target test -t ducta-visualizator-test .
docker run --rm ducta-visualizator-test
```

For the C++ sender test, build `VisualizatorSender` with a ducta CMake preset. Set
`DUCTA_VISUALIZATOR_TEST_SENDER` to the absolute path of the executable and run
`python -m pytest` from this directory. The test sends data over UDP, TCP, and shared memory.
