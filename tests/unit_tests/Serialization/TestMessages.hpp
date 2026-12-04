#pragma once

// Message types of the tests and their Serializer

#include "ducta/Core/Types/Array.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/Serialization/CdrWriter.hpp"

namespace SerializationTest {

enum class Mode : ducta::uint8_t
{
    Manual = 0,
    Lock = 1,
    Auto = 2
};

struct Rect
{
    ducta::int32_t x = 0;
    ducta::int32_t y = 0;
    ducta::int32_t width = 0;
    ducta::int32_t height = 0;
};

struct Channels
{
    float aileron = 0.0f;
    float elevator = 0.0f;
    float throttle = 0.0f;
    float rudder = 0.0f;
    ducta::Array<float, 8> aux{};
};

/* Every kind of field: primitives, string, enum, nested, fixed array, sequence */
struct Everything
{
    bool flag = false;
    double value = 0.0;
    ducta::String<32> name;
    Mode mode = Mode::Manual;
    Rect box;
    ducta::Array<ducta::int16_t, 3> small{};
    ducta::Array<Rect, 2> boxes{};
};

} // namespace SerializationTest

template <>
struct ducta::Serialization::Serializer<SerializationTest::Rect>
{
    static StringView name()
    {
        return "test/msg/Rect";
    }
    static StringView schema()
    {
        return "int32 x\nint32 y\nint32 width\nint32 height\n";
    }
    static void serialize(CdrWriter& writer, SerializationTest::Rect const& rect)
    {
        writer.write(rect.x);
        writer.write(rect.y);
        writer.write(rect.width);
        writer.write(rect.height);
    }
};

template <>
struct ducta::Serialization::Serializer<SerializationTest::Channels>
{
    static StringView name()
    {
        return "test/msg/Channels";
    }
    static StringView schema()
    {
        return "float32 aileron\nfloat32 elevator\nfloat32 throttle\nfloat32 rudder\nfloat32[8] aux\n";
    }
    static void serialize(CdrWriter& writer, SerializationTest::Channels const& channels)
    {
        writer.write(channels.aileron);
        writer.write(channels.elevator);
        writer.write(channels.throttle);
        writer.write(channels.rudder);
        writer.write(channels.aux);
    }
};

template <>
struct ducta::Serialization::Serializer<SerializationTest::Everything>
{
    static StringView name()
    {
        return "test/msg/Everything";
    }
    static StringView schema()
    {
        return "bool flag\nfloat64 value\nstring name\nuint8 mode\nRect box\nint16[3] small\nRect[2] boxes\n"
               "================================================================================\n"
               "MSG: test/Rect\nint32 x\nint32 y\nint32 width\nint32 height\n";
    }
    static void serialize(CdrWriter& writer, SerializationTest::Everything const& value)
    {
        writer.write(value.flag);
        writer.write(value.value);
        writer.write(StringView{value.name.data(), value.name.size()});
        writer.write(value.mode);
        writer.write(value.box);
        writer.write(value.small);
        writer.write(value.boxes);
    }
};
