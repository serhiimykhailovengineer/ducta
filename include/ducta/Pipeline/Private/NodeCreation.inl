#ifndef DUCTA_PIPELINE_PRIVATE_NODE_CREATION_INL
#define DUCTA_PIPELINE_PRIVATE_NODE_CREATION_INL

namespace ducta {
namespace Pipeline {
namespace Private {

template <class Configs>
class NodeCreationPlan
{
public:
    NodeCreationPlan(NodeFactory const& factory, Configs const& specs, Configuration::Diagnostics& diagnostics)
        : m_factory(factory)
        , m_specs(specs)
        , m_diagnostics(diagnostics)
    {
    }

    bool build()
    {
        bool ok = true;
        for (auto const& entry : m_specs)
        {
            if (!visit(StringView{entry.first.data(), entry.first.size()}, entry.second.config))
            {
                ok = false;
            }
        }
        return ok;
    }

    bool validate_contracts() const
    {
        bool ok = true;
        for (auto const& step : m_order)
        {
            auto const* consumer = m_factory.find_type(step.type);
            if (consumer == nullptr)
            {
                continue;
            }
            if (consumer->required.size() != step.dependencies.size())
            {
                m_diagnostics.errorf(step.config, "expected {} node dependencies", consumer->required.size());
                ok = false;
                continue;
            }

            for (size_t i = 0; i < step.dependencies.size(); ++i)
            {
                auto const& name = step.dependencies[i];
                auto const& type = m_specs.find(name)->second.type;
                auto const* provider = m_factory.find_type(StringView{type.data(), type.size()});
                if (provider != nullptr && !provides(*provider, consumer->required[i]))
                {
                    m_diagnostics.errorf(step.config, "node '{}' does not provide the contract for dependency {}",
                                         StringView{name.data(), name.size()}, i + 1);
                    ok = false;
                }
            }
        }
        return ok;
    }

    template <class Construct>
    bool construct(Nodes const& nodes, Construct& create) const
    {
        bool ok = true;
        for (auto const& step : m_order)
        {
            auto const create_node = m_factory.find(step.type);
            if (create_node == nullptr)
            {
                m_diagnostics.errorf(step.config, "unknown node type '{}' of node '{}'", step.type, step.name);
                ok = false;
            }
            else if (!create(step.name, create_node, step.config, CreationContext{nodes, step.dependencies}))
            {
                ok = false;
            }
        }
        return ok;
    }

private:
    static bool provides(NodeTypeRegistration const& provider, TypeIndex required)
    {
        for (auto const& provided : provider.provided)
        {
            if (provided == required)
            {
                return true;
            }
        }
        return false;
    }

    enum class State { Visiting, Ready, Failed };

    struct Step
    {
        StringView name;
        StringView type;
        Configuration::PropNode config;
        Span<NodeName const> dependencies;
    };

    bool visit(StringView name, Configuration::PropNode consumer)
    {
        auto state = m_states.find(name);
        if (state != m_states.end())
        {
            if (state->second == State::Visiting)
            {
                m_diagnostics.errorf(consumer, "dependency cycle at node '{}'", name);
            }
            return state->second == State::Ready;
        }

        auto const spec = m_specs.find(NodeName{name});
        if (spec == m_specs.end())
        {
            m_diagnostics.errorf(consumer, "unknown dependency node '{}'", name);
            return false;
        }

        m_states.insert(ducta::pair<StringView, State>{name, State::Visiting});
        auto const& value = spec->second;
        StringView const type{value.type.data(), value.type.size()};
        bool ok = true;
        for (auto const& dependency : value.dependencies)
        {
            if (!visit(StringView{dependency.data(), dependency.size()}, value.config))
            {
                ok = false;
            }
        }

        m_states.find(name)->second = ok ? State::Ready : State::Failed;
        if (ok)
        {
            m_order.push_back(Step{name, type, value.config, {value.dependencies.data(), value.dependencies.size()}});
        }
        return ok;
    }

    NodeFactory const& m_factory;
    Configs const& m_specs;
    Configuration::Diagnostics& m_diagnostics;
    Map<StringView, State, DUCTA_MAX_NODES> m_states;
    Vector<Step, DUCTA_MAX_NODES> m_order;
};

} // namespace Private

template <class T, class... Contracts>
void NodeFactory::register_type(NodeTypeName name, ContractList<Contracts...> catalog)
{
    register_matching<ducta::decay_t<T>>(name, catalog, ContractList<>{});
}

template <class T, class... Matches>
void NodeFactory::register_matching(NodeTypeName name, ContractList<>, ContractList<Matches...>)
{
    register_type<T, Matches...>(name);
}

template <class T, class First, class... Rest, class... Matches>
void NodeFactory::register_matching(NodeTypeName name, ContractList<First, Rest...>, ContractList<Matches...>)
{
    if constexpr (std::constructible_from<First, T&>)
    {
        register_matching<T>(name, ContractList<Rest...>{}, ContractList<Matches..., First>{});
    }
    else
    {
        register_matching<T>(name, ContractList<Rest...>{}, ContractList<Matches...>{});
    }
}

template <class Configs, class Construct>
bool NodeFactory::create_all(Configs const& specs, Nodes const& nodes, Construct& construct,
                             Configuration::Diagnostics& diagnostics) const
{
    Private::NodeCreationPlan<Configs> plan{*this, specs, diagnostics};
    return plan.build() && plan.validate_contracts() && plan.construct(nodes, construct);
}

} // namespace Pipeline
} // namespace ducta

#endif // DUCTA_PIPELINE_PRIVATE_NODE_CREATION_INL
