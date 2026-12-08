#ifndef DUCTA_STREAM_WRITER_NODE_INL
#define DUCTA_STREAM_WRITER_NODE_INL

#include "ducta/Stream/WriterNode.hpp"

namespace ducta {
namespace Stream {

inline WriterNode::WriterNode(Config const& config, Writer writer)
    : m_writer(writer), m_format(Writer::Format::Default)
{
    if (config.format == "binary")
    {
        m_format = Writer::Format::Binary;
    }
    else if (config.format == "text")
    {
        m_format = Writer::Format::Text;
    }
}

inline bool WriterNode::init()
{
    return m_writer.supports_format(m_format);
}

inline void WriterNode::iterate()
{
    if (data.ready())
    {
        auto const packets = data.value();
        for (auto const& packet : packets)
        {
            m_writer.write(packet, m_format);
        }
    }
}

inline void WriterNode::release()
{
}

} // namespace Stream
} // namespace ducta

#endif // DUCTA_STREAM_WRITER_NODE_INL
