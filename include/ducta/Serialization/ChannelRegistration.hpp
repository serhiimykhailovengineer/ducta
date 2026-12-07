#ifndef DUCTA_SERIALIZATION_CHANNEL_REGISTRATION_HPP
#define DUCTA_SERIALIZATION_CHANNEL_REGISTRATION_HPP

#include "ducta/Core/Types/StringView.hpp"
#include "ducta/IO/DeclareEvent.hpp"

namespace ducta {
namespace Serialization {

/* Channel metadata sent during serializer initialization. */
struct ChannelRegistration
{
    StringView topic;
    StringView schema_name;
    StringView schema;
};

} // namespace Serialization
} // namespace ducta

DUCTA_DECLARE_EVENT_NAME(ducta::Serialization::ChannelRegistration, "ChannelRegistration");

#endif // DUCTA_SERIALIZATION_CHANNEL_REGISTRATION_HPP
