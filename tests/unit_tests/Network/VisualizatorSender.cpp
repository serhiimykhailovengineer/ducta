#include <chrono>
#include <cstdlib>
#include <thread>

#include "ducta/IO/Connection.hpp"
#include "ducta/Network/Sender.hpp"
#include "ducta/Serialization/CdrWriter.hpp"
#include "ducta/Serialization/McapPacker.hpp"

using namespace ducta;
using namespace ducta::Serialization;

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        return EXIT_FAILURE;
    }
    Network::SenderConfig config;
    config.protocol = argv[1];
    if (config.protocol == "shm")
    {
        config.name = argv[2];
    }
    else
    {
        config.host = "127.0.0.1";
        config.port = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 10));
    }
    config.retry_frames = 1;
    Network::Sender sender{config};
    if (!sender.init())
    {
        return EXIT_FAILURE;
    }

    McapPacker packer{{64, 30}};
    constexpr ChannelRegistration channel{"/x", "test/msg/X", "int32 x\n"};
    packer.OnEvent(channel);
    if (!packer.init())
    {
        return EXIT_FAILURE;
    }
    auto connection = packer.packets.bind(IO::InputRef{sender.send});
    Bytes payload;
    CdrWriter cdr{payload};
    cdr.write(int32_t{23});

    for (uint32_t sequence = 0; sequence < 90; ++sequence)
    {
        Chrono::TimestampUS const start{1000 + int64_t{sequence} * 20000};
        packer.OnEvent(SerializedMessage{
            channel.topic, channel.schema_name, "ros2msg", channel.schema, "cdr",
            sequence, start, {payload.data(), payload.size()}});
        packer.iterate(start);
        sender.iterate();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    sender.release();
    packer.release();
    return EXIT_SUCCESS;
}
