#ifndef DUCTA_STREAM_READER_NODE_HPP
#define DUCTA_STREAM_READER_NODE_HPP

#include "ducta/IO/DefineOutputs.hpp"
#include "ducta/IO/TOutput.hpp"
#include "ducta/Stream/Reader.hpp"
#include "ducta/Pipeline/NodeContracts.hpp"

namespace ducta {
namespace Stream {

class ReaderNode
{
public:
    IO::TOutput<Reader::Packets> data;

    explicit ReaderNode(Reader reader);
    bool init();
    void iterate();
    void release();

private:
    Reader m_reader;
};

} // namespace Stream

namespace Pipeline {
template <>
struct NodeDependencies<Stream::ReaderNode>
{
    using types = ContractList<Stream::Reader>;
};
} // namespace Pipeline
} // namespace ducta

DEFINE_NODE_OUTPUTS(ducta::Stream::ReaderNode, ("data", data));

#include "ducta/Stream/Private/ReaderNode.inl"

#endif // DUCTA_STREAM_READER_NODE_HPP
