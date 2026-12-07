#ifndef DUCTA_STREAM_WRITER_INL
#define DUCTA_STREAM_WRITER_INL

#include "ducta/Stream/Writer.hpp"

namespace ducta {
namespace Stream {

inline Writer::Writer(void* object, void (*write)(void*, Span<uint8_t const>)) noexcept
    : m_object(object), m_write(write)
{
}

inline void Writer::write(Span<uint8_t const> packet) const
{
    m_write(m_object, packet);
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_WRITER_INL
