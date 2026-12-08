/**
 * @file NodeFactory.hpp
 * @brief Registry of node types that can be created by name from their configuration
 */

#ifndef DUCTA_PIPELINE_NODE_FACTORY_HPP
#define DUCTA_PIPELINE_NODE_FACTORY_HPP

#include <concepts>
#include <type_traits>

#include "ducta/Core/Config.hpp"

#include "ducta/Core/Capacity.hpp"

#include "ducta/Configuration/Decode.hpp"
#include "ducta/Configuration/Diagnostics.hpp"
#include "ducta/Configuration/NodeConfig.hpp"
#include "ducta/Configuration/PropTree.hpp"

#include "ducta/Core/TypeTraits.hpp"
#include "ducta/Core/Types/Map.hpp"
#include "ducta/Core/Types/StringView.hpp"
#include "ducta/Core/Utility.hpp"

#include "ducta/Pipeline/NodeStorage.hpp"
#include "ducta/Pipeline/Nodes.hpp"
#include "ducta/Core/Types/Span.hpp"

namespace ducta {
namespace Pipeline {

using NodeTypeName = StringView;

struct CreationContext
{
    Nodes const& nodes;
    Span<NodeName const> dependencies;
};

/*
 * @brief Decodes the configuration of one node type and constructs the node in storage
 * @param config Configuration of the node; an invalid handle means "no configuration"
 * @return true if the node was created; false if diagnostics reported an error (nothing is
 *         constructed in that case). Warnings do not prevent creation.
 */
using CreateNodeFn = bool (*)(
    NodeStorage& storage,
    Configuration::PropNode config,
    CreationContext const& context,
    Configuration::Diagnostics& diagnostics);

struct NodeTypeRegistration
{
    CreateNodeFn create;
    Span<TypeIndex const> required;
    Span<TypeIndex const> provided;
};

namespace Private {

template <class... Contracts>
Span<TypeIndex const> contract_types(ContractList<Contracts...>)
{
    if constexpr (sizeof...(Contracts) == 0)
    {
        return {};
    }
    else
    {
        static TypeIndex const types[] = {ducta::type_id<Contracts>()...};
        return {types, sizeof...(Contracts)};
    }
}

template <class T, class... Contracts>
constexpr bool check_constructor(ContractList<Contracts...>)
{
    if constexpr (Configuration::has_config_v<T>)
    {
        return std::is_constructible_v<T, Configuration::config_t<T> const&, Contracts...>;
    }
    else
    {
        return std::is_constructible_v<T, Contracts...>;
    }
}

template <class... Contracts>
constexpr size_t contract_count(ContractList<Contracts...>)
{
    return sizeof...(Contracts);
}

template <class T>
bool created(T const* node, Configuration::PropNode config, Configuration::Diagnostics& diagnostics)
{
    if (node == nullptr)
    {
        diagnostics.error(config, "not enough node storage");
        return false;
    }
    return true;
}

template <class T, class Provided, class... Args>
bool construct_node(
    ContractList<>, size_t, CreationContext const&, NodeStorage& storage,
    Configuration::PropNode config, Configuration::Diagnostics& diagnostics, Args&&... args)
{
    return created(storage.construct_with_contracts<T>(Provided{}, ::ducta::forward<Args>(args)...), config, diagnostics);
}

template <class T, class Provided, class Contract, class... Rest, class... Args>
bool construct_node(
    ContractList<Contract, Rest...>, size_t index, CreationContext const& context, NodeStorage& storage,
    Configuration::PropNode config, Configuration::Diagnostics& diagnostics, Args&&... args)
{
    auto const& configured_name = context.dependencies[index];
    StringView const name{configured_name.data(), configured_name.size()};
    auto const provider = context.nodes.get_node(name);
    if (!provider)
    {
        diagnostics.errorf(config, "dependency node '{}' is not available", name);
        return false;
    }
    Optional<Contract> contract;
    if (!provider->node.resolve_contract(ContractRequest{contract}))
    {
        diagnostics.errorf(config, "node '{}' does not provide the contract for dependency {}", name, index + 1);
        return false;
    }
    return construct_node<T, Provided>(ContractList<Rest...>{}, index + 1, context, storage, config, diagnostics,
                             ::ducta::forward<Args>(args)..., ::ducta::move(*contract));
}

/*
 * CreateNodeFn of T. Nodes declaring `using Config = ...` are constructed with the decoded
 * configuration (T(Config const&)); a missing configuration (invalid handle) means a default
 * Config, which still has to pass its ConfigRules. Unknown parameters are reported as warnings
 * and do not prevent creation. Nodes without Config are value-initialised; parameters given to
 * them are ignored with a warning.
 */
template <class T, class Provided = ContractList<>>
bool create_node(NodeStorage& storage, Configuration::PropNode config, CreationContext const& context,
                 Configuration::Diagnostics& diagnostics)
{
    using Dependencies = typename NodeDependencies<T>::types;
    if (context.dependencies.size() != contract_count(Dependencies{}))
    {
        diagnostics.errorf(config, "expected {} node dependencies", contract_count(Dependencies{}));
        return false;
    }
    if constexpr (Configuration::has_config_v<T>)
    {
        using Config = Configuration::config_t<T>;
        Config value{};
        bool const ok =
            config.valid()
                ? Configuration::decode(config, value, diagnostics)
                : Configuration::validate(config, static_cast<Config const&>(value), diagnostics);
        if (!ok)
        {
            return false;
        }
        return construct_node<T, Provided>(Dependencies{}, 0, context, storage, config, diagnostics,
                                 static_cast<Config const&>(value));
    }
    else
    {
        if (config.valid() && !(config.is_object() && config.size() == 0))
        {
            /* Parameters the node does not know about are ignored, like unknown fields */
            diagnostics.warning(config, "node type takes no configuration, parameters are ignored");
        }
        return construct_node<T, Provided>(Dependencies{}, 0, context, storage, config, diagnostics);
    }
}

} // namespace Private

/*
 * @brief Maps a node type name (e.g. "Gain" in a configuration) to the function creating it
 * @note Types are usually registered in the global instance() by DECLARE_NODE (DeclareNode.hpp)
 *       during static initialisation; separate instances are useful for tests. Nodes are
 *       created and owned by NodeManager.
 */
class NodeFactory
{
public:
    using Container = Map<NodeTypeName, NodeTypeRegistration const*, DUCTA_MAX_NODE_TYPES>;

    NodeFactory() = default;

    static NodeFactory& instance()
    {
        static NodeFactory factory;
        return factory;
    }

    /*
     * @brief Register node type T under name; name must outlive the factory (e.g. a string
     *        literal). A name that is already registered keeps its first type.
     */
    template <class T, class... Contracts>
    void register_type(NodeTypeName name)
    {
        using NodeType = ::ducta::decay_t<T>;
        static_assert(Private::check_constructor<NodeType>(typename NodeDependencies<NodeType>::types{}),
                      "The node constructor must accept its configuration and its declared dependencies");
        static NodeTypeRegistration const registration{
            &Private::create_node<NodeType, ContractList<Contracts...>>,
            Private::contract_types(typename NodeDependencies<NodeType>::types{}),
            Private::contract_types(ContractList<Contracts...>{})};
        m_types.insert(::ducta::pair<NodeTypeName, NodeTypeRegistration const*>(name, &registration));
    }

    /* Register the contracts in the catalog that T supports. */
    template <class T, class... Contracts>
    void register_type(NodeTypeName name, ContractList<Contracts...> catalog);

    template <class Configs, class Construct>
    bool create_all(Configs const& specs, Nodes const& nodes, Construct& construct,
                    Configuration::Diagnostics& diagnostics) const;

    /* Creating function of the type, or nullptr if the name is unknown */
    CreateNodeFn find(NodeTypeName name) const
    {
        auto const* registration = find_type(name);
        return registration != nullptr ? registration->create : nullptr;
    }

    NodeTypeRegistration const* find_type(NodeTypeName name) const
    {
        auto it = m_types.find(name);
        return it != m_types.end() ? it->second : nullptr;
    }

    bool contains(NodeTypeName name) const
    {
        return find(name) != nullptr;
    }

    size_t size() const noexcept
    {
        return m_types.size();
    }

    auto begin() const noexcept
    {
        return m_types.begin();
    }

    auto end() const noexcept
    {
        return m_types.end();
    }

private:
    template <class T, class... Matches>
    void register_matching(NodeTypeName name, ContractList<> candidates, ContractList<Matches...> matches);

    template <class T, class First, class... Rest, class... Matches>
    void register_matching(NodeTypeName name, ContractList<First, Rest...> candidates, ContractList<Matches...> matches);

    Container m_types;
};

namespace Private {

/* Registers T in NodeFactory::instance() when constructed (used by DECLARE_NODE) */
template <class T, class... Contracts>
struct NodeRegistrar
{
    explicit NodeRegistrar(NodeTypeName name)
    {
        NodeFactory::instance().register_type<T, Contracts...>(name);
    }
};

} // namespace Private

} // namespace Pipeline
} // namespace ducta

#include "ducta/Pipeline/Private/NodeCreation.inl"

#endif // DUCTA_PIPELINE_NODE_FACTORY_HPP
