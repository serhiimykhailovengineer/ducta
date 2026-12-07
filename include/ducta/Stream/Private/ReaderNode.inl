#ifndef DUCTA_STREAM_READER_NODE_INL
#define DUCTA_STREAM_READER_NODE_INL

#include "ducta/Stream/ReaderNode.hpp"

namespace ducta {
namespace Stream {

inline ReaderNode::ReaderNode(Reader reader) : m_reader(reader)
{
}

inline bool ReaderNode::init()
{
    return true;
}

inline void ReaderNode::iterate()
{
    auto const packets = m_reader.read();
    if (!packets.empty())
    {
        data.set(packets);
    }
}

inline void ReaderNode::release()
{
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_READER_NODE_INL
