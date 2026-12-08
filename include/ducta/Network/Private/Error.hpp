/**
 * @file Error.hpp
 * @brief Private error helpers of the Network module
 */

#ifndef DUCTA_NETWORK_PRIVATE_ERROR_HPP
#define DUCTA_NETWORK_PRIVATE_ERROR_HPP

#include "ducta/Core/Algorithms/Format.hpp"
#include "ducta/Core/Types/Error.hpp"
#include "ducta/Core/Types/StringView.hpp"

namespace ducta {
namespace Network {
namespace Private {

inline StringView text_of(Error const& error)
{
    return StringView{error.message.data(), error.message.size()};
}

inline Error make_error(StringView text)
{
    Error error;
    format_to(error.message, "{}", text);
    return error;
}

/* Error with the text "<operation>: <reason>" */
inline Error make_error(StringView operation, StringView reason)
{
    Error error;
    format_to(error.message, "{}: {}", operation, reason);
    return error;
}

} // namespace Private
} // namespace Network
} // namespace ducta

#endif // DUCTA_NETWORK_PRIVATE_ERROR_HPP
