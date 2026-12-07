# Visualizator: architecture

Status: design, agreed on 2026-12-07. Nothing in this document is implemented yet.

## 1. Goal

Ducta programs (on a PC and on ESP32 / ESP8266) send their serialized data to a separate
program on a PC: the **Visualizator**. Visualizator shows the data live in Lichtblick
(Foxglove WebSocket protocol) and records it to MCAP files.

Ducta does not contain Foxglove code. A device only serializes (CDR), frames the data as MCAP
records and sends raw bytes. Everything that is large or specific to a viewer stays in the
Visualizator.

```
 Device (ducta, PC or ESP)                              PC
 +--------------------------------------------+         +--------------------------------------+
 | SerializerNode<A> --+                      |         | tools/visualizator (Python, Docker)        |
 | SerializerNode<B> --+-> McapPacker -> Sender |--UDP-->|  sources -> record parser -+-> live |
 |        ...        --+   (events)  (packets)|--TCP-->|                            |  (8765) |--> Lichtblick
 |                                            |--SHM-->|                            +-> MCAP  |
 +--------------------------------------------+         +--------------------------------------+
```

## 2. Wire format: a stream of MCAP records

The bytes on the wire are MCAP records (https://mcap.dev/spec). There is no MCAP magic, no
Header record and no Footer record on the wire: Visualizator adds them when it writes a file.

Each record:

| Bytes | Field  | Type   | Note                          |
|-------|--------|--------|-------------------------------|
| 1     | opcode | uint8  |                               |
| 8     | length | uint64 | bytes of the content          |
| N     | content|        |                               |

All integers are little-endian. A String is uint32 length + UTF-8 bytes (no NUL). Times are
nanoseconds.

Only three record types are used:

**Schema (opcode 0x03)**

| Bytes | Field    | Type   | Value                                   |
|-------|----------|--------|-----------------------------------------|
| 2     | id       | uint16 | 1, 2, ... (0 is not allowed)            |
| 4+N   | name     | String | `Serializer<T>::name()`, e.g. `geometry_msgs/msg/Point` |
| 4+N   | encoding | String | `ros2msg`                               |
| 4+N   | data     | uint32 length + bytes | `Serializer<T>::schema()` |

**Channel (opcode 0x04)**

| Bytes | Field            | Type   | Value                                |
|-------|------------------|--------|--------------------------------------|
| 2     | id               | uint16 | 1, 2, ...                            |
| 2     | schema_id        | uint16 | the id of a Schema record            |
| 4+N   | topic            | String | the topic of the serializer node     |
| 4+N   | message_encoding | String | `cdr`                                |
| 4+N   | metadata         | Map    | empty: uint32 0                      |

**Message (opcode 0x05)**

| Bytes | Field        | Type   | Value                                       |
|-------|--------------|--------|---------------------------------------------|
| 2     | channel_id   | uint16 | the id of a Channel record                  |
| 4     | sequence     | uint32 | `SerializedMessage::sequence`               |
| 8     | log_time     | uint64 | device: start of the frame (ns)             |
| 8     | publish_time | uint64 | device: start of the frame (ns)             |
| N     | data         | bytes  | the CDR bytes of the serializer, unchanged  |

The overhead of a Message record is 31 bytes.

### 2.1 Packets

The packer gives **packets**. A packet is a list of whole records; a record is never split
between packets.

- UDP: one packet = one datagram.
- TCP: the packets are written one after another to the byte stream; the receiver finds the
  records by their length.
- SHM: one packet = one entry of the ring (section 4).

A packet has at most `max_packet_bytes` (configuration of the packer; default 1400, so that a
datagram is not fragmented on Ethernet or WiFi). A Message record that is larger than
`max_packet_bytes` is dropped, and the packer logs the first drop of each channel.

### 2.2 Announcements

UDP can lose datagrams, and Visualizator can start after the device. Thus the packer sends the
Schema and Channel records of all known channels:

- before the first Message record of a new channel, in the same frame;
- again every `announce_interval_ms` (configuration; default 1000) for all channels.

Visualizator ignores a Schema or Channel record that it already has with the same content. A
Message record of an unknown channel is dropped (and counted) until the channel is announced.

### 2.3 Times

The device sets `log_time` and `publish_time` to the start time of the frame (the pipeline
clock; on an ESP this is the time since boot). Visualizator keeps the device time in
`publish_time` and sets `log_time` to the time when it received the packet (Unix time). Thus
Lichtblick and the MCAP file show real dates, and the device time stays available.

## 3. Changes in ducta

Ducta needs both modules: `Network` (branch `feature/network`, with the uncommitted fixes of
the review) and `Serialization` (branch `feature/cdr-support`). Work on a branch that has both.

### 3.1 McapPacker node (module Serialization)

`include/ducta/Serialization/McapPacker.hpp` (+ `Private/McapPacker.inl`).

- Gets the `SerializedMessage` events (`SupportedEvents = EventList<SerializedMessage>`).
- Knows nothing about the network.
- For each new topic: a Schema record (one per distinct schema name) and a Channel record.
  Channel and schema ids start at 1.
- Keeps the records of one frame and gives them in `iterate(Chrono::TimestampUS)` as the output
  `packets`: a list of packets, each at most `max_packet_bytes`.
- Puts the pipeline after all serializer nodes and before the Sender.
- The data of an event is valid only during `OnEvent`: the packer copies it into its buffer.

Configuration:

| Field                  | Default | Rule              |
|------------------------|---------|-------------------|
| `max_packet_bytes`     | 1400    | at least 64       |
| `announce_interval_ms` | 1000    | 0: only once      |

Capacities (embedded backend; the standard backend grows its buffers):

- `DUCTA_MCAP_MAX_CHANNELS` (profile values 32 / 8);
- `DUCTA_MCAP_FRAME_BYTES`: the bytes of all records of one frame (profile values 8192 / 1024).
  When the records of a frame do not fit, the packer drops the Message records that do not fit
  and logs the first drop.

### 3.2 McapUnpacker node (module Serialization)

The reverse of the packer, for ducta programs that read such a stream (for example a PC program
that gets data from an ESP).

- Input `received`: the list output of a `Receiver` (each item: one datagram, the TCP bytes of
  the frame, or one SHM entry).
- Keeps the Schema and Channel tables of the stream; joins the TCP bytes of a record that came
  in more than one frame.
- Emits one `SerializedMessage` event for each Message record of a known channel.
- Not on the critical path of Visualizator: do it after Visualizator works.

### 3.3 Sender: input `send`

`Sender` has one data input, `send`, with the type of `Receiver::Received`
(`Span<Span<uint8_t const> const>`). Connect `McapPacker.packets` to `Sender.send`.
Each item goes as one datagram (UDP), one write to the stream (TCP), one WebSocket message
(WS) or one ring entry (SHM). Use `link` to share a socket with a `Receiver`.

### 3.4 Transport "shm" (module Network)

A new protocol for `Receiver` and `Sender`: one writer and any number of readers on the same
computer. Only Linux, macOS and Windows; not on ESP (`DUCTA_NETWORK_SHM`, default 1 on those
platforms, 0 on others).

Configuration: `protocol: "shm"`, `name` (new field: the name of the segment), `capacity`
(new field, Sender only: bytes of the ring; default 1 MiB; a power of two).

Names:

| Platform    | ducta (C++)                               | Visualizator (Python)                  |
|-------------|-------------------------------------------|----------------------------------------|
| Linux, macOS| `shm_open("/ducta.<name>")`               | `SharedMemory(name="ducta.<name>", track=False)` |
| Windows     | `CreateFileMappingA(..., "ducta.<name>")` | `SharedMemory(name="ducta.<name>", track=False)` |

`track=False` needs Python 3.13 or later: without it the resource tracker of Python deletes a
segment that it did not make when Visualizator stops.

The Sender makes the segment (and deletes it in `release()` on POSIX). A Receiver that does not
find the segment tries again every second.

Layout (little-endian, 64-byte header, then `capacity` bytes of data):

| Offset | Bytes | Field          | Note                                                        |
|--------|-------|----------------|-------------------------------------------------------------|
| 0      | 8     | magic          | `DUCTASHM`                                                  |
| 8      | 4     | version        | 1                                                           |
| 12     | 4     | header_size    | 64                                                          |
| 16     | 4     | capacity       | bytes of data, a power of two                               |
| 20     | 4     | reserved       | 0                                                           |
| 24     | 8     | session        | a random value of the writer; changes when a writer starts  |
| 32     | 8     | write_position | bytes written since the start (atomic, release store)       |
| 40     | 8     | write_limit    | End of the entry that the writer starts to write (atomic)   |
| 48     | 16    | reserved       | 0                                                           |

Entries at `data[position % capacity]`: uint32 size, then the payload, then padding to a
multiple of 8. If the entry does not fit before the end of the data, the writer writes the size
`0xFFFFFFFF` (a wrap mark) and the entry starts at offset 0 (the position goes to the next
multiple of `capacity`). An entry has at most `capacity / 2` bytes.

The writer never waits. It sets `write_limit` before it writes an entry or a wrap mark.
It sets `write_position` (release) after the entry is complete.

A reader keeps its own `read_position`:

1. Read `write_position` (acquire). If `write_position - read_position > capacity`, the reader
   was too slow: log the loss and set `read_position = write_position`.
2. Read the entry and copy the payload.
3. Read `write_position` and `write_limit`. If either is more than `capacity` bytes ahead of
   the start of the entry, drop the copy. Set `read_position = write_position`.
4. If `session` changed, a new writer started: set `read_position = write_position`.

Try the segment name again each second. On POSIX, a writer can make a new segment with the
same name while a reader still has the old segment open.

### 3.5 Remove

The Foxglove module that was made in the cloud (`ducta/Foxglove`, `foxglove.patch`) is not
used. The Foxglove protocol is now in Visualizator only.

## 4. Visualizator

A Python program in the ducta repository, only for PCs. It runs in Docker.

```
tools/visualizator/
  Dockerfile
  pyproject.toml             # ducta_visualizator command
  requirements.txt          # foxglove-sdk, mcap (pinned versions)
  requirements-dev.txt      # pytest, websockets
  README.md
  ducta_visualizator/
    __main__.py             # command line, signals, main loop
    records.py              # stream parser of MCAP records (no dependency)
    sources.py              # UDP, TCP server, SHM, serial
    shm.py                  # ring reader of section 3.4
    channels.py             # tables per source, conflicts of topics
    sinks.py                # live server (foxglove-sdk), MCAP file (mcap)
  tests/
    test_records.py
    test_shm.py
    test_end_to_end.py
```

### 4.1 Command line

```
ducta_visualizator [--ws-host 0.0.0.0] [--ws-port 8765]
             [--mcap PATH | --mcap-dir DIR] [--name ducta-visualizator] [--stats-interval 10]
             [--listen ADDRESS]...
```

At least one source. Use `udp:HOST:PORT`, `tcp:HOST:PORT`,
`shm:NAME`, or `serial:DEVICE[:BAUD]`. TCP accepts incoming connections. Serial reads a
stream of MCAP records on Linux. The default baud rate is 115200.
`--mcap-dir` makes one file per run, with the start time in its name.

### 4.2 Behavior

- **Sources.** Each UDP sender address, TCP connection, SHM segment and serial device is one
  source. A source has its own Schema and Channel tables (ids are only unique in one source).
- **Topics.** A topic goes to the viewer as is. If two sources send the same topic with a
  different schema, the second gets the prefix `/<source>/` (source: address:port or the SHM
  name), and Visualizator logs it once.
- **Live view.** `foxglove-sdk`: `start_server(name, host, port)`, one `foxglove.Channel` per
  Visualizator channel with `Schema(name, encoding="ros2msg", data=...)` and `message_encoding="cdr"`;
  `channel.log(data, log_time=...)`.
- **File.** `mcap` package (`mcap.writer.Writer`), so that the file keeps `publish_time` (the
  device time) and `log_time` (the receive time) separately. Chunked, with an index; closed
  correctly on SIGINT and SIGTERM (`docker stop`).
- **Errors.** A record that is not valid: drop the rest of the datagram, or close and reset the
  TCP stream. Never stop Visualizator because of a source.
- **Statistics.** Every `--stats-interval` seconds: per source packets, messages, drops
  (unknown channel, bad record, SHM loss).

### 4.3 Docker

- Image `python:3.13-slim`, a user that is not root, `ENTRYPOINT ["python", "-m", "ducta_visualizator"]`.
- Linux: `docker run --network host --ipc host -v $PWD/recordings:/recordings ducta-visualizator
  --mcap-dir /recordings --listen udp:0.0.0.0:14560 --listen shm:telemetry`.
  `--ipc host` is necessary for SHM with programs outside the container.
- macOS and Windows: Docker runs in a VM: SHM with programs on the host is not possible there
  (run Visualizator without Docker, or use UDP/TCP). Publish the ports: `-p 8765:8765
  -p 14560:14560/udp`.

## 5. Tests

- ducta (gtest, std / etl / etl-mcu): packer byte layout against fixed bytes; packets never
  split a record and respect `max_packet_bytes`; announcements (first message, interval);
  unpacker round trip; SHM ring (wrap, overrun, torn read, new session) with two processes or
  two threads.
- Golden files: a ducta test writes a packet stream to `tests/data/mcap_stream.bin`; the
  Python tests read the same file. This keeps the two sides in agreement.
- Visualizator (pytest): record parser (all fields, cut records, bad lengths); SHM reader against a
  ring made by the test; end to end: send datagrams and TCP bytes to Visualizator, then read the
  MCAP file with `mcap.reader` and check topics, schemas, data and both times; connect to the
  live server with `websockets` (subprotocol `foxglove.sdk.v1`), subscribe and check the
  data.
- Platforms: compile ducta for Windows, ESP8266 and ESP32 (packer on all; SHM not on ESP).

## 6. Order of work

1. Packet lists on the Sender input `send`.
2. McapPacker + its tests + golden file.
3. Visualizator: parser, UDP and TCP sources, live view, MCAP file, Docker, tests.
4. SHM in ducta + SHM source in Visualizator + tests.
5. McapUnpacker.

## 7. Open points

- `ros2msg` schemas that use other types (`builtin_interfaces/Time` and others) must contain
  their definitions after a `====` line (the ROS 2 convention). The serializers of ducta must
  give such complete schemas; Visualizator does not check them.
- One SHM writer per segment. More writers need more segments.
- WebSocket from the device directly to Visualizator (`protocol: "ws"` in the Sender) is
  possible later; UDP, TCP and SHM come first.
