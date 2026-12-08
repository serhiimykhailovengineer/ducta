#include <chrono>
#include <cstdlib>
#include <thread>

#include "ducta/IO/Connection.hpp"
#include "ducta/Network/ShmWriterNode.hpp"
#include "ducta/Network/TCPClientNode.hpp"
#include "ducta/Network/UDPNode.hpp"
#include "ducta/Stream/WriterNode.hpp"
#include "ducta/Serialization/CdrWriter.hpp"
#include "ducta/Serialization/McapPacker.hpp"

using namespace ducta;
using namespace ducta::Serialization;

namespace {

template <class Node>
int send_frames(Node& node)
{
    McapPacker packer{{64, 30}};
    constexpr ChannelRegistration channel{"/x", "test/msg/X", "int32 x\n"};
    packer.OnEvent(channel);
    if (!packer.init())
    {
        return EXIT_FAILURE;
    }
    if (!node.init())
    {
        return EXIT_FAILURE;
    }
    Stream::WriterNode writer{{}, Stream::Writer{node}};
    auto connection = packer.packets.bind(IO::InputRef{writer.data});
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
        node.iterate();
        writer.iterate();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    node.release();
    packer.release();
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        return EXIT_FAILURE;
    }
    StringView const protocol{argv[1]};
    if (protocol == "udp")
    {
        Network::UDPNodeConfig config;
        config.host = "127.0.0.1";
        config.port = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 10));
        Network::UDPNode udp{config};
        return send_frames(udp);
    }
    if (protocol == "tcp")
    {
        Network::TCPClientNodeConfig config;
        config.host = "127.0.0.1";
        config.port = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 10));
        config.retry_frames = 1;
        Network::TCPClientNode tcp{config};
        return send_frames(tcp);
    }
#if DUCTA_NETWORK_SHM
    if (protocol == "shm")
    {
        Network::ShmWriterNodeConfig config;
        config.name = argv[2];
        Network::ShmWriterNode shm{config};
        return send_frames(shm);
    }
#endif
    return EXIT_FAILURE;
}
