/**
 * @file Serializer.hpp
 * @brief How a type is serialized: its schema and its CDR writer
 *
 * A type becomes serializable with a specialization of Serializer:
 *
 *     template <>
 *     struct ducta::Serialization::Serializer<Messages::Channels>
 *     {
 *         // Schema name and text, as a ROS 2 .msg (schema encoding "ros2msg")
 *         static StringView name() { return "autopilot/msg/Channels"; }
 *         static StringView schema() { return "float32 aileron\nfloat32 elevator\n..."; }
 *
 *         static void serialize(CdrWriter& writer, Messages::Channels const& value)
 *         {
 *             writer.write(value.aileron);
 *             ...
 *         }
 *     };
 *
 * A nested type is written with writer.write(value) if it has a Serializer too; its definition
 * then follows the main one in schema(), after a line of '=' and "MSG: <name>", as ROS 2 does.
 */

#ifndef DUCTA_SERIALIZATION_SERIALIZER_HPP
#define DUCTA_SERIALIZATION_SERIALIZER_HPP

#include "ducta/Core/Config.hpp"

#include "ducta/Core/TypeTraits.hpp"

namespace ducta {
namespace Serialization {

class CdrWriter;

/* Specialized for every serializable type (see above) */
template <class T, class = void>
struct Serializer;

template <class T, class = void>
struct is_serializable : ::ducta::false_type
{
};

template <class T>
struct is_serializable<T, ::ducta::void_t<decltype(sizeof(Serializer<T>))>> : ::ducta::true_type
{
};

template <class T>
constexpr bool is_serializable_v = is_serializable<T>::value;

} // namespace Serialization
} // namespace ducta

#endif // DUCTA_SERIALIZATION_SERIALIZER_HPP
