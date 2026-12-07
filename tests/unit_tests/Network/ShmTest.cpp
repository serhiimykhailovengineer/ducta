#include "ducta/Network/Receiver.hpp"
#include "ducta/Network/Sender.hpp"

#if DUCTA_NETWORK_SHM

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "ducta/IO/Connection.hpp"
#include "ducta/Network/Private/ShmMapping.hpp"

using namespace ducta;
using namespace ducta::Network;
using namespace ducta::Network::Private;

namespace {

std::string segment_name()
{
    uint64_t random = 0;
    EXPECT_TRUE(secure_random(reinterpret_cast<uint8_t*>(&random), sizeof(random)));
    return "dct" + std::to_string(random);
}

Sender::Config sender_config(std::string const& name)
{
    Sender::Config config;
    config.protocol = "shm";
    config.name = name.c_str();
    config.capacity = 128;
    return config;
}

Receiver::Config receiver_config(std::string const& name)
{
    Receiver::Config config;
    config.protocol = "shm";
    config.name = name.c_str();
    return config;
}

struct Reader
{
    Receiver node;
    IO::TInput<Receiver::Received const&> input;
    IO::Connection connection;

    explicit Reader(std::string const& name)
        : node(receiver_config(name))
        , connection(node.received.bind(IO::InputRef{input}))
    {
    }

    std::vector<std::vector<uint8_t>> read()
    {
        node.iterate();
        std::vector<std::vector<uint8_t>> result;
        if (input.ready())
        {
            for (auto span : input.value())
            {
                result.emplace_back(span.begin(), span.end());
            }
        }
        return result;
    }
};

void send_value(Sender& sender, uint8_t value)
{
    uint8_t payload[36];
    for (auto& item : payload)
    {
        item = value;
    }
    Span<uint8_t const> const bytes{payload, sizeof(payload)};
    Sender::Packets const packets{&bytes, 1};
    sender.send.notify(packets);
    sender.iterate();
}

} // namespace

TEST(ShmTest, two_readers_get_entries_across_a_wrap)
{
    auto const name = segment_name();
    Sender sender{sender_config(name)};
    Reader first{name};
    Reader second{name};
    ASSERT_TRUE(sender.init());
    ASSERT_TRUE(first.node.init());
    ASSERT_TRUE(second.node.init());

    std::thread producer([&] {
        for (uint8_t value = 1; value <= 3; ++value)
        {
            send_value(sender, value);
        }
    });
    producer.join();

    std::vector<std::vector<uint8_t>> expected;
    for (uint8_t value = 1; value <= 3; ++value)
    {
        expected.emplace_back(36, value);
    }
    EXPECT_EQ(first.read(), expected);
    EXPECT_EQ(second.read(), expected);

    std::thread wrapping([&] { send_value(sender, 4); });
    wrapping.join();
    EXPECT_EQ(first.read(), (std::vector<std::vector<uint8_t>>{std::vector<uint8_t>(36, 4)}));
    EXPECT_EQ(second.read(), (std::vector<std::vector<uint8_t>>{std::vector<uint8_t>(36, 4)}));
}

TEST(ShmTest, a_reader_skips_entries_after_an_overrun)
{
    auto const name = segment_name();
    Sender sender{sender_config(name)};
    Reader reader{name};
    ASSERT_TRUE(sender.init());
    ASSERT_TRUE(reader.node.init());

    std::thread producer([&] {
        for (uint8_t value = 1; value <= 4; ++value)
        {
            send_value(sender, value);
        }
    });
    producer.join();

    EXPECT_TRUE(reader.read().empty());
    send_value(sender, 5);
    EXPECT_EQ(reader.read(), (std::vector<std::vector<uint8_t>>{std::vector<uint8_t>(36, 5)}));
}

TEST(ShmTest, a_reader_drops_an_entry_before_the_writer_commits_the_overwrite)
{
    auto const name = segment_name();
#if defined(_WIN32)
    auto const native_name = "ducta." + name;
#else
    auto const native_name = "/ducta." + name;
#endif
    ShmMapping writer;
    ASSERT_TRUE(writer.create(native_name.c_str(), shm_header_bytes + 128));
#if !defined(_WIN32)
    struct Unlink
    {
        std::string const& name;
        ~Unlink() { ::shm_unlink(name.c_str()); }
    } unlink{native_name};
#endif
    auto* header = writer.data;
    for (size_t i = 0; i < sizeof(shm_magic); ++i)
    {
        shm_byte(header + i, shm_magic[i]);
    }
    shm_u32(header + 8, 1);
    shm_u32(header + 12, shm_header_bytes);
    shm_u32(header + 16, 128);
    shm_store(header + shm_session_offset, 1);

    Reader reader{name};
    ASSERT_TRUE(reader.node.init());
    auto* data = header + shm_header_bytes;
    std::thread producer([&] {
        for (size_t offset : {0, 40, 80})
        {
            shm_u32(data + offset, 36);
            shm_byte(data + offset + 4, 10);
        }
        shm_store(header + shm_limit_offset, 120);
        shm_store(header + shm_position_offset, 120);
        shm_store(header + shm_limit_offset, 168);
        shm_u32(data + 120, shm_wrap);
        shm_byte(data + 4, 20);
    });
    producer.join();

    EXPECT_TRUE(reader.read().empty());
    shm_store(header + shm_position_offset, 168);
    auto const actual = reader.read();
    ASSERT_EQ(actual.size(), 1u);
    ASSERT_EQ(actual[0].size(), 36u);
    EXPECT_EQ(actual[0][0], 20);
}

TEST(ShmTest, a_reader_attaches_to_a_new_writer_session)
{
    auto const name = segment_name();
    Sender sender{sender_config(name)};
    Reader reader{name};
    ASSERT_TRUE(sender.init());
    ASSERT_TRUE(reader.node.init());
    send_value(sender, 1);
    ASSERT_EQ(reader.read().size(), 1u);

    sender.release();
    std::thread producer([&] {
        EXPECT_TRUE(sender.init());
        send_value(sender, 2);
    });
    producer.join();

    std::this_thread::sleep_for(std::chrono::milliseconds(1050));
    EXPECT_TRUE(reader.read().empty());
    send_value(sender, 3);
    EXPECT_EQ(reader.read(), (std::vector<std::vector<uint8_t>>{std::vector<uint8_t>(36, 3)}));
}

#endif
