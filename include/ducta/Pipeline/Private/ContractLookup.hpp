#ifndef DUCTA_PIPELINE_PRIVATE_CONTRACT_LOOKUP_HPP
#define DUCTA_PIPELINE_PRIVATE_CONTRACT_LOOKUP_HPP

#include "ducta/Core/Types/Optional.hpp"
#include "ducta/Core/Types/TypeIndex.hpp"
#include "ducta/Pipeline/NodeContracts.hpp"

namespace ducta {
namespace Pipeline {
namespace Private {

template <class Contract, class Node>
bool copy_contract(Node& node, ContractRequest const& request)
{
    auto* result = request.result_for<Contract>();
    if (result == nullptr)
    {
        return false;
    }
    result->emplace(ContractAdapter<Node, Contract>::make(node));
    return true;
}

template <class Node, class... Contracts>
bool find_contract(Node& node, ContractRequest const& request, ContractList<Contracts...>)
{
    return (copy_contract<Contracts>(node, request) || ... || false);
}

} // namespace Private
} // namespace Pipeline
} // namespace ducta

#endif // DUCTA_PIPELINE_PRIVATE_CONTRACT_LOOKUP_HPP
