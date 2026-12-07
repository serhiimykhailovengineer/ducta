#ifndef DUCTA_CORE_TYPETRAITS_HPP
#define DUCTA_CORE_TYPETRAITS_HPP

#include "ducta/Core/Config.hpp"

#if defined(DUCTA_USE_EMBEDDED_BACKEND)
#include <etl/type_traits.h>
#include "ducta/Core/ETLProfile.hpp"

#else

#include <type_traits>
#include <utility>

#endif

namespace ducta {

#if defined(DUCTA_USE_EMBEDDED_BACKEND)

using true_type = etl::true_type;
using false_type = etl::false_type;

using etl::decay;

template <class T>
using decay_t = typename decay<T>::type;

using etl::is_same;
using etl::is_same_v;

using etl::is_reference;

using etl::conditional_t;

using etl::enable_if;
using etl::enable_if_t;

template <class T>
using remove_cv_t = typename etl::remove_cv<T>::type;

template <class T>
using remove_reference_t = typename etl::remove_reference<T>::type;

using etl::is_floating_point_v;
using etl::is_integral_v;
using etl::is_signed_v;

using etl::is_enum;

#else

using true_type = std::true_type;
using false_type = std::false_type;

using std::is_same;
using std::is_same_v;

using std::decay;

using std::decay_t;

using std::is_reference;

using std::conditional_t;

using std::enable_if;
using std::enable_if_t;

template <class T>
using remove_cv_t = typename std::remove_cv<T>::type;
template <class T>
using remove_reference_t = typename std::remove_reference<T>::type;

using std::is_floating_point_v;
using std::is_integral_v;
using std::is_signed_v;

using std::is_enum;

#endif

template <class...>
using void_t = void;

} // namespace ducta

#endif // DUCTA_CORE_TYPETRAITS_HPP