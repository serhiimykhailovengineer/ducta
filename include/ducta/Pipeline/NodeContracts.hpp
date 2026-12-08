#ifndef DUCTA_PIPELINE_NODE_CONTRACTS_HPP
#define DUCTA_PIPELINE_NODE_CONTRACTS_HPP

#include "ducta/Core/Types/Optional.hpp"
#include "ducta/Core/Types/TypeIndex.hpp"

namespace ducta {
namespace Pipeline {

template <class... Contracts>
struct ContractList
{
};

template <class Node>
struct NodeDependencies
{
    using types = ContractList<>;
};

template <class Node, class Contract>
struct ContractAdapter
{
    static Contract make(Node& node)
    {
        return Contract{node};
    }
};

/* A request borrows the result slot for one lookup. */
class ContractRequest
{
public:
    template <class Contract>
    explicit ContractRequest(Optional<Contract>& result)
        : m_type(ducta::type_id<Contract>()), m_result(&result)
    {
        static_assert(ducta::is_same_v<Contract, ducta::decay_t<Contract>>, "Use an unqualified contract type");
    }

    template <class Contract>
    Optional<Contract>* result_for() const
    {
        return m_type == ducta::type_id<Contract>() ? static_cast<Optional<Contract>*>(m_result) : nullptr;
    }

private:
    TypeIndex m_type;
    void* m_result;
};

} // namespace Pipeline
} // namespace ducta

#endif // DUCTA_PIPELINE_NODE_CONTRACTS_HPP
