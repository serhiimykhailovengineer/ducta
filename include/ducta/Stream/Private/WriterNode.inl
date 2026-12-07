#ifndef DUCTA_STREAM_WRITER_NODE_INL
#define DUCTA_STREAM_WRITER_NODE_INL

#include "ducta/Stream/WriterNode.hpp"

namespace ducta {
namespace Stream {

inline WriterNode::WriterNode(Writer writer) : m_writer(writer)
{
}

inline bool WriterNode::init()
{
    return true;
}

inline void WriterNode::iterate()
{
    if (data.ready())
    {
        auto const packets = data.value();
        for (auto const& packet : packets)
        {
            m_writer.write(packet);
        }
    }
}

inline void WriterNode::release()
{
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_WRITER_NODE_INL
