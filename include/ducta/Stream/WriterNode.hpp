#ifndef DUCTA_STREAM_WRITER_NODE_HPP
#define DUCTA_STREAM_WRITER_NODE_HPP

#include "ducta/Configuration/DefineConfig.hpp"
#include "ducta/Core/Types/String.hpp"
#include "ducta/IO/DefineInputs.hpp"
#include "ducta/IO/TInput.hpp"
#include "ducta/Stream/Writer.hpp"
#include "ducta/Pipeline/NodeContracts.hpp"

namespace ducta {
namespace Stream {

struct WriterNodeConfig
{
    String<DUCTA_CONFIG_MAX_STRING_LENGTH> format;
};

class WriterNode
{
public:
    using Config = WriterNodeConfig;
    using Packets = Span<Span<uint8_t const> const>;
    IO::TInput<Packets const&> data;

    WriterNode(Config const& config, Writer writer);
    bool init();
    void iterate();
    void release();

private:
    Writer m_writer;
    Writer::Format m_format;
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

DEFINE_CONFIG(ducta::Stream::WriterNodeConfig, ("format", format));

DEFINE_CONFIG_RULES(ducta::Stream::WriterNodeConfig,
    ("format", config.format.empty() || config.format == "binary" || config.format == "text",
     "use binary or text")
);

#include "ducta/Stream/Private/WriterNode.inl"

#endif // DUCTA_STREAM_WRITER_NODE_HPP
