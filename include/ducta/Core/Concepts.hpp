#ifndef DUCTA_CORE_CONCEPTS_HPP
#define DUCTA_CORE_CONCEPTS_HPP

#include <concepts>
#include <type_traits>

namespace ducta {

/* A mutable provider has no const or volatile qualifier and has a different type from the contract. */
template <class Provider, class Contract>
concept MutableProvider = std::same_as<Provider, std::remove_cv_t<Provider>> && !std::same_as<Provider, Contract>;

} // namespace ducta

#endif // DUCTA_CORE_CONCEPTS_HPP
