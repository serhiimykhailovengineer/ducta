#include <chrono>
#include <cstdlib>
#include <thread>

#include "ducta/IO/Connection.hpp"
#include "ducta/Network/Sender.hpp"
#include "ducta/Network/UDPNode.hpp"
#include "ducta/Stream/WriterNode.hpp"
#include "ducta/Pipeline/NodeRef.hpp"
#include "ducta/Serialization/CdrWriter.hpp"
#include "ducta/Serialization/McapPacker.hpp"

using namespace ducta;
using namespace ducta::Serialization;

namespace {

template <class Sender, class Poll>
int send_frames(Sender& sender, IO::TInput<McapPacker::Packets const&>& input, Poll poll)
{
    McapPacker packer{{64, 30}};
    constexpr ChannelRegistration channel{"/x", "test/msg/X", "int32 x\n"};
    packer.OnEvent(channel);
    if (!packer.init())
    {
        return EXIT_FAILURE;
    }
    auto connection = packer.packets.bind(IO::InputRef{input});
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
        poll();
        sender.iterate();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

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
        auto const writer = Pipeline::NodeRef{udp}.get_contract<Stream::Writer>();
        if (!writer || !udp.init())
        {
            return EXIT_FAILURE;
        }
        Stream::WriterNode sender{*writer};
        auto const result = send_frames(sender, sender.data, [&] { udp.iterate(); });
        udp.release();
        return result;
    }

    Network::SenderConfig config;
    config.protocol = argv[1];
    if (protocol == "shm")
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
    auto const result = send_frames(sender, sender.send, [] {});
    sender.release();
    return result;
}
