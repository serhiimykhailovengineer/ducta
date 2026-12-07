#ifndef DUCTA_STREAM_WRITER_NODE_HPP
#define DUCTA_STREAM_WRITER_NODE_HPP

#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/Stream/Writer.hpp"
#include "ducta/Pipeline/NodeContracts.hpp"

namespace ducta {
namespace Stream {

class WriterNode
{
public:
    using Packets = Span<Span<uint8_t const> const>;
    IO::TInput<Packets const&> data;

    explicit WriterNode(Writer writer);
    bool init();
    void iterate();
    void release();

private:
    Writer m_writer;
};

} // namespace Stream

namespace Pipeline {
template <>
struct NodeDependencies<Stream::WriterNode>
{
    using types = ContractList<Stream::Writer>;
};
} // namespace Pipeline
} // namespace ducta

DEFINE_NODE_INPUTS(ducta::Stream::WriterNode, ("data", data));

#include "ducta/Stream/Private/WriterNode.inl"

#endif // DUCTA_STREAM_WRITER_NODE_HPP
