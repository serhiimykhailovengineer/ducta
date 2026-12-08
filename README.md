# ducta

[![CI](https://github.com/serhiimykhailovengineer/ducta/actions/workflows/ci.yml/badge.svg)](https://github.com/serhiimykhailovengineer/ducta/actions/workflows/ci.yml)

Ducta — modular C++ data-flow framework for connecting and executing computational nodes.

Header-only, C++20. Two backends: `std` (standard library, Boost, fmt) and `etl` (Embedded
Template Library: fixed capacities, no heap, works with `-fno-exceptions`).

## Using Ducta in a project

### Configuration: `ducta_config.hpp`

The application configures Ducta in one header named `ducta_config.hpp`, placed in an include
directory seen by **every** source file that includes Ducta (see `include/ducta/Core/Config.hpp`
and `include/ducta/Core/Capacity.hpp`):

```cpp
// ducta_config.hpp
#pragma once
#define DUCTA_USE_EMBEDDED_BACKEND   // or DUCTA_USE_STD_BACKEND (default; PlatformIO: embedded)
#define DUCTA_CAPACITY_PROFILE_MCU   // small capacities, no execution trace
#define DUCTA_MAX_NODES 24           // any capacity
```

The capacities change the layout of Ducta types, so the whole program must use the same ones.
Every source file that includes Ducta checks this before `main()` and calls `ducta::fatal_error` if
another file was compiled with other capacities or another backend (`DUCTA_NO_CAPACITY_CHECK`
removes the check). Set each value in one place: `ducta_config.hpp`, or the compile definitions
of the package (CMake / Conan options below).

The embedded backend needs two platform functions from the application, unless
`DUCTA_USE_HOST_PLATFORM` provides them on a computer: `etl_get_steady_clock()` and
`ducta_sleep_for_us()` (see `examples/platformio/src/platform.cpp`).

### CMake: FetchContent

```cmake
include(FetchContent)
FetchContent_Declare(ducta
    GIT_REPOSITORY https://github.com/serhiimykhailovengineer/ducta.git
    GIT_TAG v0.3.0)
set(DUCTA_BACKEND etl)              # std (default) or etl
FetchContent_MakeAvailable(ducta)

target_link_libraries(app PRIVATE ducta::ducta)
```

The dependencies are found with `find_package` (`etl` 20.46 or newer, or `Boost` and `fmt`), unless the project
already defines their targets (`etl::etl`, `Boost::headers`, `fmt::fmt`), e.g. with FetchContent
as well. Tests are built only when Ducta is the top-level project (`DUCTA_BUILD_TESTS`).

### CMake: installed package

```bash
cmake -S ducta -B build -DDUCTA_BACKEND=etl -DDUCTA_BUILD_TESTS=OFF
cmake --install build --prefix /opt/ducta
```

```cmake
find_package(ducta 0.1 CONFIG REQUIRED)
target_link_libraries(app PRIVATE ducta::ducta)
```

### Conan

```bash
conan create . -o "ducta/*:backend=etl"   # into the local cache (or upload to your remote)
```

```python
# conanfile.py of the application
requires = "ducta/0.3.0"
default_options = {"ducta/*:backend": "etl", "ducta/*:capacity_profile": "mcu"}
```

Options: `backend` (`std`, `etl`), `capacity_profile` (`default`, `mcu`), `tracing` (unset: the
profile's default), `logging` (`True`, `False`). With CMakeDeps: `find_package(ducta)` and `ducta::ducta`. The package is
checked by `test_package/`.

### PlatformIO

```ini
; platformio.ini
lib_deps = https://github.com/serhiimykhailovengineer/ducta.git#v0.3.0
build_unflags = -std=gnu++11 -std=gnu++14
build_flags = -std=gnu++20 -I include    ; include/ducta_config.hpp, for the libraries too
```

PlatformIO selects the embedded backend and installs ETL. A complete program (STM32, ESP32,
ESP8266, Arduino UNO R4 and the computer as `native`) is in `examples/platformio/`.

### Logging

Ducta and the nodes log through `ducta::Log::logger()` (`ducta/Utils/Log.hpp`). Records go to
the attached sinks; without sinks nothing is written. Each sink has its own header in
`ducta/Utils/Log/`, so only the included ones are compiled in:

| Header | Writes to |
|---|---|
| `ConsoleSink.hpp` | stdout, warnings and errors to stderr |
| `FileSink.hpp` | a file it opens, or any `std::FILE*` |
| `CallbackSink.hpp` | a function of the application (a UART driver, a queue, UDP, ...) |
| `PrintSink.hpp` | an Arduino `Print` (`Serial`, a TCP client, ...) |
| `TextSink.hpp` | base (CRTP) of the above: one text line per record, to write anywhere else |

```cpp
#include "ducta/Utils/Log/ConsoleSink.hpp"
#include "ducta/Utils/Log/FileSink.hpp"

ducta::Log::ConsoleSink console;
ducta::Log::FileSink file{"pipeline.log"};
ducta::Log::logger().add_sink(console);                          // info and above (the default level)
ducta::Log::logger().add_sink(file, ducta::Log::Level::Warning); // warnings and errors only
ducta::Log::logger().set_time_source(+[] { return ducta::Chrono::SteadyClock{}.now(); });

DUCTA_LOG_INFO("node '{}' created", name);   // [12.345678] [info] create:42: node 'gain' created
```

A sink needs no base class: any type with
`void write(Log::Level, StringView message, char const* function, uint32_t line, Chrono::TimestampUS timestamp)`
(and, optionally, `void flush()`) can be attached. The logger keeps its address and one function
per sink type; it does not own it.

A message is formatted only when a sink takes its level, into `DUCTA_LOG_MESSAGE_LENGTH`
characters on the stack. `DUCTA_LOG_LEVEL` (0 debug ... 4 off; CMake `-DDUCTA_LOG_LEVEL=warning`)
removes the less important calls from the program. `DUCTA_ENABLE_LOGGING 0` (CMake
`-DDUCTA_ENABLE_LOGGING=OFF`, Conan `logging=False`) builds without logging: the calls compile
to nothing, their arguments are not evaluated, and the logger does nothing; create your sinks
under `#if DUCTA_ENABLE_LOGGING` so that they are not compiled in either. The logger is not
thread-safe yet.

### Serialization (CDR)

`ducta/Serialization/` turns node outputs into messages that transport nodes (an MCAP file,
UDP, serial, ...) send or store. Values are encoded in CDR (XCDR1, little endian, the encoding of
ROS 2 messages) with a ROS 2 `.msg` schema, which tools such as Lichtblick and Foxglove decode.
A type becomes serializable with a `Serializer<T>` specialization:

```cpp
#include "ducta/Serialization/SerializerNode.hpp"

template <>
struct ducta::Serialization::Serializer<Messages::Channels>
{
    static StringView name()
    {
        return "autopilot/msg/Channels";
    }
    static StringView schema()
    {
        return "float32 aileron\nfloat32 elevator\nfloat32 throttle\nfloat32 rudder\nfloat32[8] aux\n";
    }
    static void serialize(CdrWriter& writer, Messages::Channels const& value)
    {
        writer.write(value.aileron);
        writer.write(value.elevator);
        writer.write(value.throttle);
        writer.write(value.rudder);
        writer.write(value.aux);   // fixed array: float32[8]
    }
};

DUCTA_DECLARE_SERIALIZER_NODE(CdrChannels, Messages::Channels);
```

```json
"cdr_channels": { "type": "CdrChannels", "config": { "topic": "channels" } }
{ "channel_mapping.channels": "cdr_channels.value" }
```

Each new value of the input `value` is emitted as the event `SerializedMessage` (topic, schema,
sequence, start time of the frame, CDR bytes) to every node handling it. `CdrWriter` writes
primitives, strings, enumerations, fixed arrays, sequences (`write_sequence`, `write_bytes`),
`builtin_interfaces/Time` (`write_time`) and nested types with a `Serializer`. With the embedded
backend a message has at most `DUCTA_MAX_SERIALIZED_BYTES` (a larger one is dropped and logged);
the standard backend has no limit.

A node gets the start time of the frame if it has `iterate(Chrono::TimestampUS)` instead of
`iterate()`; it is the same for every node of the frame.

### McapPacker

`McapPacker` puts CDR messages into packets of complete MCAP records. Put it after the
serializer nodes and before `WriterNode`. Connect the `packets` output to
`WriterNode.data`.

```cpp
#include "ducta/Serialization/McapPacker.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"

DECLARE_NODE(McapPacker, ducta::Serialization::McapPacker);
```

- `max_packet_bytes` sets the maximum packet size. The default is 1400. The minimum is 64.
- `announce_interval_ms` sets the time between repeated Schema and Channel records.
  The default is 1000. Set it to 0 to send these records only with the first message.
- The embedded backend uses `DUCTA_MCAP_MAX_CHANNELS` and `DUCTA_MCAP_FRAME_BYTES`.
  Their default values are 32 and 8192. The MCU profile uses 8 and 1024.
  Increase `DUCTA_NODE_STORAGE_BYTES` to hold the packer and the other nodes if you use
  the default static node storage.

At startup, the serializer nodes register their topics and schemas. The packer can start
only if each announcement fits in a packet and the frame can hold all announcements.
During operation, the packer drops messages that exceed the packet or frame capacity.

### McapUnpacker

`McapUnpacker` reads a stream of MCAP records. Connect `ReaderNode.data` to the
unpacker's `received` input.

```cpp
#include "ducta/Serialization/McapUnpacker.hpp"
#include "ducta/Pipeline/DeclareNode.hpp"

DECLARE_NODE(McapUnpacker, ducta::Serialization::McapUnpacker);
```

The unpacker keeps the Schema and Channel records. It joins parts of a TCP record that
arrive in different frames. It emits a `SerializedMessage` event for each Message record
with a known channel and schema. The event timestamp is the publish time in microseconds.
The embedded backend uses `DUCTA_MCAP_MAX_CHANNELS` for the tables and
`DUCTA_MCAP_FRAME_BYTES` for record storage. Increase `DUCTA_NODE_STORAGE_BYTES` if
necessary to hold the unpacker and the other nodes.

### Visualizator

Visualizator receives the packets from ducta and shows the data in Lichtblick. It can also
record the data to an MCAP file. See the [Visualizator setup and test instructions](tools/visualizator/README.md).

### Shared memory

Use `ShmWriterNode` and `ShmReaderNode` on Linux, macOS, or Windows to send data between
programs on the same computer. Set the same `name` in the writer and each reader.
Use one writer per name. Set the writer's `capacity` to a power of two in bytes.
The default is 1 MiB.

Use `WriterNode` with a dependency on `ShmWriterNode` and `ReaderNode` with a dependency
on `ShmReaderNode`. The writer writes one ring entry for each item in `WriterNode.data`.
Each entry, with its size field and padding, uses at most half the ring. Each reader has its
own position. If the writer goes more than a full ring ahead, the reader reports the loss
and starts at the current write position.

The reader checks for a new segment each second. A new writer session starts the reader
at the current write position. Set `DUCTA_NETWORK_SHM=0` to turn off shared memory.
Shared memory is off on ESP.

### Stream

The `ducta::Stream` module contains the `Reader` and `Writer` contracts and the
`ReaderNode` and `WriterNode` nodes. The nodes connect packet lists to the pipeline.

For a byte stream, the provider gives the reader a view of the available bytes and a function
that consumes them. `read(buffer)` reads up to the size of the buffer. `read_until(buffer, '\n')`
reads up to the delimiter or the end of the buffer. It consumes the delimiter and reports when
it found it. The delimiter is not copied. If more bytes are necessary, keep the partial result
and read again. For HTTP header lines, use `read_until(buffer, "\r\n")`. The provider keeps
an incomplete delimiter and includes it with the next available bytes. The calls do not wait.
A reader that only provides packets reports an error for these byte operations.

### Network (UDP, TCP, WebSocket)

#### Shared UDP socket with node dependencies

`UDPNode` owns the socket. `ReaderNode` gets its `Reader` contract and gives packets on
`data`. `WriterNode` gets its `Writer` contract and writes the packets from its `data` input.
List the provider names in constructor order in `dependencies`.

```json
{
  "nodes": {
    "udp": { "type": "UDPNode", "config": { "local_port": 14560 } },
    "rx": { "type": "ReaderNode", "dependencies": ["udp"], "config": {} },
    "tx": { "type": "WriterNode", "dependencies": ["udp"], "config": {} }
  },
  "pipeline": { "order": ["udp", "rx", "tx"] }
}
```

Give the factory one catalog of contracts for the application. During registration, the
factory checks which contracts can be constructed from a reference to the node.

```cpp
ducta::Pipeline::NodeFactory factory;
auto const contracts = ducta::Pipeline::ContractList<ducta::Stream::Reader, ducta::Stream::Writer>{};
factory.register_type<ducta::Network::UDPNode>("UDPNode", contracts);
factory.register_type<ducta::Stream::ReaderNode>("ReaderNode", contracts);
factory.register_type<ducta::Stream::WriterNode>("WriterNode", contracts);
ducta::DuctaEngine<> engine{clock, factory};
```

For packets, `Reader` requires `read()` to return a packet list. For a byte stream, it
requires `peek()` to return a byte span and `consume(size_t)` to return void.
`Writer` requires `write(Span<uint8_t const>)` to return void.

Put each provider before its consumers in
`pipeline.order`. The factory sorts the dependency graph before it constructs any node.
It rejects missing providers and cycles at this step. Then it checks the dependency count and
the registered contract types before it constructs any node. After configuration, the
application can get a contract by name:

```cpp
ducta::Optional<ducta::Stream::Writer> writer;
auto result = engine.get_node("udp", writer);
```

The contract is valid until the engine clears or replaces the nodes.

The `ducta/Network` module sends and receives data of other programs. `Address` (IPv4) and
`UDPSocket` and `TCPSocket` are classes that you can also use without a node. The socket backend comes from the
platform:

| Platform | Backend |
|---|---|
| Linux, macOS | BSD sockets |
| ESP32 (ESP-IDF, Arduino) | BSD sockets (lwIP) |
| Windows | Winsock 2 (CMake and Conan link `ws2_32`, and `bcrypt` for the WebSocket masks) |
| ESP8266 (Arduino) | `WiFiUDP`, `WiFiClient`, `WiFiServer` |

To select the backend yourself, define `DUCTA_NETWORK_BACKEND` as `DUCTA_NETWORK_BACKEND_BSD`,
`DUCTA_NETWORK_BACKEND_WINSOCK` or `DUCTA_NETWORK_BACKEND_ARDUINO` (for example the Arduino
backend on an ESP32).

Each transport node owns its connection. Use `ReaderNode` to read packet lists and
`WriterNode` to send them. Use the transport node name in the `dependencies` list.
To use one socket in both directions, give both nodes the same dependency.

Register the transport with a catalog of stream contracts. Register the data nodes
with the same factory. Pass this factory to the engine constructor.

```cpp
#include "ducta/DuctaEngine.hpp"
#include "ducta/Network/TCPClientNode.hpp"
#include "ducta/Stream/ReaderNode.hpp"
#include "ducta/Stream/WriterNode.hpp"

ducta::Pipeline::NodeFactory factory{ducta::Pipeline::NodeFactory::instance()};
using Contracts = ducta::Pipeline::ContractList<ducta::Stream::Reader, ducta::Stream::Writer>;
factory.register_type<ducta::Network::TCPClientNode>("TCPClientNode", Contracts{});
factory.register_type<ducta::Stream::ReaderNode>("ReaderNode");
factory.register_type<ducta::Stream::WriterNode>("WriterNode");
```

```json
"nodes": {
  "tcp": { "type": "TCPClientNode", "config": { "host": "127.0.0.1", "port": 5760 } },
  "in":  { "type": "ReaderNode", "dependencies": ["tcp"] },
  "out": { "type": "WriterNode", "dependencies": ["tcp"] }
},
"pipeline": {
  "order": ["tcp", "in", "decoder", "encoder", "out"],
  "connections": [ { "in.data": "decoder.bytes" }, { "encoder.packets": "out.data" } ]
}
```

| Node | Configuration | Operation |
|---|---|---|
| `UDPNode` | `local_port` | Receives datagrams and sends replies to the source of the last datagram. |
| `UDPNode` | `host`, `port`, optional `local_port` | Sends to the configured address and receives replies. |
| `TCPClientNode` | `host`, `port`, `retry_frames` | Connects to the server. Retries after 100 frames by default. |
| `TCPServerNode` | `local_port` | Listens and keeps one client. Accepts the next client when the current client disconnects. |
| `WSClientNode` | `host`, `port`, optional `path`, `retry_frames` | Connects to a WebSocket server. |
| `WSServerNode` | `local_port` | Listens for up to `DUCTA_MAX_WS_CLIENTS` clients (2, or 1 with the MCU profile). |

Use only the transport node and `WriterNode` to send telemetry. Use only the transport node
and `ReaderNode` to receive data. Each item in `data` is one UDP datagram, the TCP bytes
of one frame on read, or one WebSocket message.

WebSocket (RFC 6455):

- The node joins message fragments and answers ping and close frames. A server sends
  each message to all connected clients.
- `subprotocol`: the client asks for it, and the server accepts it if the client asks for it
  (for Foxglove / Lichtblick: `foxglove.websocket.v1`).
- `format` on a WebSocket node: `binary` (default) or `text` (the bytes must be UTF-8).
- The nodes follow RFC 6455 strictly: a server answers 400 (or 426 for another version) to a
  request that is not a correct upgrade, a client closes on an answer that is not exactly 101 or
  selects what it did not ask for, frames with a length that is not in its shortest form close
  with 1002, and text messages and close reasons that are not UTF-8 close with 1007.
- A client must finish the opening handshake in `DUCTA_WS_HANDSHAKE_TIMEOUT_MS` (5000); else the
  server closes the connection, so that idle connections cannot keep its places.
- The masks of client frames and the handshake key come from the secure random source of the
  platform (`BCryptGenRandom`, `arc4random_buf`, `getrandom`, `esp_fill_random`,
  `os_get_random`).
- Each connection has two buffers of `DUCTA_WS_BUFFER_BYTES` (4096, `mcu`: 1024) with the
  embedded backend: the longest message and the handshake of the client (a browser sends about
  500 bytes) must fit. The standard backend grows them (at most 16 MiB).
- Set `DUCTA_NETWORK_WEBSOCKET=0` to turn off the WebSocket nodes.

Set `discard_incoming` to `true` on a `WSClientNode` or `WSServerNode` that sends
messages without a `ReaderNode`. The node drops incoming data messages and still
answers ping and close frames. The default is `false`, which makes incoming messages
available to `ReaderNode`.

```json
"nodes": {
  "ws": { "type": "WSClientNode", "config": {
    "host": "127.0.0.1", "port": 8765, "discard_incoming": true
  } },
  "out": { "type": "WriterNode", "dependencies": ["ws"] }
}
```

Set `format` on each `WriterNode` to send text and binary messages over the same
WebSocket connection. An empty or absent writer format uses the transport format.
An explicit writer format requires a transport that supports format selection.
Put `ws` before both writers in the pipeline order.

```json
"nodes": {
  "ws": { "type": "WSServerNode", "config": { "local_port": 8765 } },
  "text_out": { "type": "WriterNode", "dependencies": ["ws"], "config": { "format": "text" } },
  "binary_out": { "type": "WriterNode", "dependencies": ["ws"], "config": { "format": "binary" } }
}
```

C++ code can also select the format in each call to `Stream::Writer::write`.
Use the contract while the transport node is active. The call returns `false`
if the transport does not support the selected format.

```cpp
auto writer = engine.get_node<ducta::Stream::Writer>("ws");
if (writer)
{
    writer->write(text_packet, ducta::Stream::Writer::Format::Text);
    writer->write(binary_packet, ducta::Stream::Writer::Format::Binary);
}
```

- The nodes never wait. A datagram or bytes that cannot go (no connection, no destination yet,
  full buffer) are dropped; the node logs the first drop and the pipeline continues.
- Receive limits for one frame: `DUCTA_MAX_RECEIVED_PER_FRAME` items (16, `mcu`: 4). With the
  embedded backend the items have at most `DUCTA_RECEIVE_BUFFER_BYTES` together (2048, `mcu`:
  512), and a datagram is read only if `DUCTA_MAX_DATAGRAM_BYTES` are free (1472, `mcu`: 256; a
  longer datagram is cut). The rest stays in the system and comes in the next frames. The list
  and its bytes are valid until the next frame.
- TCP bytes that the system cannot take at once wait in a buffer of `DUCTA_TCP_BUFFER_BYTES`
  (512, `mcu`: 128).
- Increase `DUCTA_NODE_STORAGE_BYTES` if the default static storage cannot hold all nodes.
- `init()` returns an error if the host has no address or the port is not free. A host name is
  resolved in `init()` (on a microcontroller, connect the WiFi first). On the Arduino backend
  `TCPSocket::connect()` waits until the connection is ready or has failed.

### Serialization (CDR)

`ducta/Serialization/` turns node outputs into messages that transport nodes (an MCAP file,
UDP, serial, ...) send or store. Values are encoded in CDR (XCDR1, little endian, the encoding of
ROS 2 messages) with a ROS 2 `.msg` schema, which tools such as Lichtblick and Foxglove decode.
A type becomes serializable with a `Serializer<T>` specialization:

```cpp
#include "ducta/Serialization/SerializerNode.hpp"

template <>
struct ducta::Serialization::Serializer<Messages::Channels>
{
    static StringView name()
    {
        return "autopilot/msg/Channels";
    }
    static StringView schema()
    {
        return "float32 aileron\nfloat32 elevator\nfloat32 throttle\nfloat32 rudder\nfloat32[8] aux\n";
    }
    static void serialize(CdrWriter& writer, Messages::Channels const& value)
    {
        writer.write(value.aileron);
        writer.write(value.elevator);
        writer.write(value.throttle);
        writer.write(value.rudder);
        writer.write(value.aux);   // fixed array: float32[8]
    }
};

DUCTA_DECLARE_SERIALIZER_NODE(CdrChannels, Messages::Channels);
```

```json
"cdr_channels": { "type": "CdrChannels", "config": { "topic": "channels" } }
{ "channel_mapping.channels": "cdr_channels.value" }
```

Each new value of the input `value` is emitted as the event `SerializedMessage` (topic, schema,
sequence, start time of the frame, CDR bytes) to every node handling it. `CdrWriter` writes
primitives, strings, enumerations, fixed arrays, sequences (`write_sequence`, `write_bytes`),
`builtin_interfaces/Time` (`write_time`) and nested types with a `Serializer`. With the embedded
backend a message has at most `DUCTA_MAX_SERIALIZED_BYTES` (a larger one is dropped and logged);
the standard backend has no limit.

A node gets the start time of the frame if it has `iterate(Chrono::TimestampUS)` instead of
`iterate()`; it is the same for every node of the frame.


## Developing Ducta

Requirements: CMake ≥ 3.25, Conan 2, a C++20 compiler, and [just](https://github.com/casey/just) (optional).

The framework supports two backends. Each has a Release and a Debug CMake preset, built into `build/<preset>`:

| Preset      | Backend                        | Build type |
|-------------|--------------------------------|------------|
| `std`       | Standard (Boost, fmt)          | Release    |
| `etl`       | Embedded (ETL)                 | Release    |
| `etl-mcu`   | Embedded (ETL), MCU capacities | Release    |
| `std-debug` | Standard (Boost, fmt)          | Debug      |
| `etl-debug` | Embedded (ETL)                 | Debug      |

Conan dependencies (of every backend, and the tests: `conanfile.py` with `develop=True`) are
shared by all presets and installed into `build/conan`.

```bash
just configure [preset|all]    # install Conan deps + configure CMake (default: std)
just build     [preset|all]    # build
just test      [preset|all]    # run tests
just test etl Pipeline         # run tests matching a regex
just check     [preset|all]    # build tests, then run them
just all                       # configure + build + test every preset
just clean     [preset|all]    # remove build dirs (default: all)
```

Without `just`, the equivalent commands are:

```bash
./project/configure.sh std                  # or: etl, etl-mcu, std-debug, etl-debug, all
cmake --build --preset std
ctest --preset std
cmake --workflow --preset std               # configure + build + test (after conan install)
```

### Capacities and microcontrollers

The embedded backend sizes its fixed containers with compile-time capacities (see
`include/ducta/Core/Capacity.hpp`). Every capacity is a CMake option (a compile definition of
`ducta::ducta`); an empty option keeps the value of the selected profile:

```bash
cmake --preset etl -DDUCTA_CAPACITY_PROFILE=mcu       # small capacities, no execution trace
cmake --preset etl -DDUCTA_MAX_NODES=32               # one capacity
cmake --preset etl -DDUCTA_ENABLE_TRACING=OFF         # no trace buffers and trace code
```

Without CMake, define them in `ducta_config.hpp` (see above).
The library compiles with `-fno-exceptions`: misuse such as reading an input that is not ready
then calls `DUCTA_PANIC_HANDLER(message)` if the application defines it, and `std::abort()`. With
the standard backend and `-fno-exceptions` the application defines `boost::throw_exception`
(see `tests/no_exceptions/NoExceptionsApp.cpp`).

### Continuous integration

`.github/workflows/ci.yml` builds and tests the Release presets `std`, `etl` and `etl-mcu` on
Linux and macOS for every pull request and every push to `main`, with the same commands as above. It also
builds the PlatformIO example for every environment of `examples/platformio/platformio.ini`
(the computer, STM32 Nucleo-F446RE, ESP32, ESP8266, Arduino UNO R4 Minima) and runs the native one.

### VS Code

Requires the C/C++ extension (`ms-vscode.cpptools`).

- **Tasks** (`Terminal → Run Task`): `Configure`, `Build` (default, `Cmd/Ctrl+Shift+B`), `Test` (default test task, takes a regex filter), `Build and Test`, `Clean`. Each asks for a preset.
- **Debugging** (`Run and Debug`), using lldb on macOS and gdb on Linux:
  - `Launch test (std-debug)` / `Launch test (etl-debug)` builds the Debug preset, then runs the test executable you pick with an optional `--gtest_filter`.
  - `Attach to process` attaches to a running test process; choose the preset and executable it was built from.
