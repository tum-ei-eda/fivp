// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file macros.hpp
/// @date 2021-05-28
/// @brief various macros and templates
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_UTIL_MACROS_HPP__
#define __PROXYFABRIC_UTIL_MACROS_HPP__

#include <string>
#include <cstring>          // for strlen()
#include <boost/format.hpp> // boost::str used in BOOST_TO_FORMAT

#define __LIKELY(x) __builtin_expect(!!(x), 1)
#define __UNLIKELY(x) __builtin_expect(!!(x), 0)

#define BOOST_TO_FORMAT(_format_str_, _value_) boost::str(boost::format((_format_str_)) % ((unsigned long long)_value_))

#define TO_HEXSTR_4(_integer_) BOOST_TO_FORMAT("%1x", (_integer_))

#define TO_HEXSTR_04(_integer_) BOOST_TO_FORMAT("%01x", (_integer_))

#define TO_HEXSTR_0x4(_integer_) BOOST_TO_FORMAT("0x%1x", (_integer_))

#define TO_HEXSTR_0x04(_integer_) BOOST_TO_FORMAT("0x%01x", (_integer_))

#define TO_HEXSTR_8(_integer_) BOOST_TO_FORMAT("%2x", (_integer_))

#define TO_HEXSTR_08(_integer_) BOOST_TO_FORMAT("%02x", (_integer_))

#define TO_HEXSTR_0x8(_integer_) BOOST_TO_FORMAT("0x%2x", (_integer_))

#define TO_HEXSTR_0x08(_integer_) BOOST_TO_FORMAT("0x%02x", (_integer_))

#define TO_HEXSTR_16(_integer_) BOOST_TO_FORMAT("%4x", (_integer_))

#define TO_HEXSTR_016(_integer_) BOOST_TO_FORMAT("%04x", (_integer_))

#define TO_HEXSTR_0x16(_integer_) BOOST_TO_FORMAT("0x%4x", (_integer_))

#define TO_HEXSTR_0x016(_integer_) BOOST_TO_FORMAT("0x%04x", (_integer_))

#define TO_HEXSTR_32(_integer_) BOOST_TO_FORMAT("%8x", (_integer_))

#define TO_HEXSTR_032(_integer_) BOOST_TO_FORMAT("%08x", (_integer_))

#define TO_HEXSTR_0x32(_integer_) BOOST_TO_FORMAT("0x%8x", (_integer_))

#define TO_HEXSTR_0x032(_integer_) BOOST_TO_FORMAT("0x%08x", (_integer_))

#define TO_HEXSTR_64(_integer_) BOOST_TO_FORMAT("%16x", (_integer_))

#define TO_HEXSTR_064(_integer_) BOOST_TO_FORMAT("%016x", (_integer_))

#define TO_HEXSTR_0x64(_integer_) BOOST_TO_FORMAT("0x%16x", (_integer_))

#define TO_HEXSTR_0x064(_integer_) BOOST_TO_FORMAT("0x%016x", (_integer_))

#define TO_HEXSTR_0x(_integer_) BOOST_TO_FORMAT("0x%x", (_integer_))
#define TO_HEXSTR(_integer_) BOOST_TO_FORMAT("%x", (_integer_))

#define BOOST_TO_STRING(_value_) boost::lexical_cast<std::string>((_value_))

#define CHOOSE_EX(_cond_, _true_, _false_) (_cond_) ? (_true_) : (_false_)

#define CSV_CONCAT(a, b) pf::util::concatenate((a), ",", (b))

#define PP_TO_STR(a) _TO_STR(a)
#define _TO_STR(a) #a

#define PP_CCAT(X, Y) PP_CCAT2(X, Y)
#define PP_CCAT2(X, Y) X##Y
#define PP_CCAT_2 CAT
#define PP_CCAT_3(X, Y, Z) PP_CCAT(X, PP_CCAT(Y, Z))
#define PP_CCAT_4(A, X, Y, Z) PP_CCAT(A, PP_CCAT_3(X, Y, Z))

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxyfabric
namespace pf
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for utility stuff
namespace util
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief (hiding) namespace utlitily details
/// \details This section is based on: https://stackoverflow.com/a/18899027
namespace detail
{

template <typename>
struct string_size_impl;

template <size_t N>
struct string_size_impl<const char[N]>
{
    static constexpr size_t size(const char (&)[N]) { return N - 1; }
};

template <size_t N>
struct string_size_impl<char[N]>
{
    static size_t size(char (&s)[N]) { return N ? strlen(s) : 0; }
};

template <>
struct string_size_impl<char>
{
    static size_t size(char) { return 1; }
};

template <>
struct string_size_impl<const char *>
{
    static size_t size(const char *s) { return s ? strlen(s) : 0; }
};

template <>
struct string_size_impl<char *>
{
    static size_t size(char *s) { return s ? strlen(s) : 0; }
};

template <>
struct string_size_impl<std::string>
{
    static size_t size(const std::string &s) { return s.size(); }
};

template <typename String>
size_t string_size(String &&s)
{
    using noref_t = typename std::remove_reference<String>::type;
    using string_t =
        typename std::conditional<std::is_array<noref_t>::value, noref_t, typename std::remove_cv<noref_t>::type>::type;
    return string_size_impl<string_t>::size(s);
}

template <typename...>
struct concatenate_impl;

template <typename String>
struct concatenate_impl<String>
{
    static size_t size(String &&s) { return string_size(s); }
    static void concatenate(std::string &result, String &&s) { result += s; }
};

template <typename String, typename... Rest>
struct concatenate_impl<String, Rest...>
{
    static size_t size(String &&s, Rest &&...rest)
    {
        return string_size(s) + concatenate_impl<Rest...>::size(std::forward<Rest>(rest)...);
    }
    static void concatenate(std::string &result, String &&s, Rest &&...rest)
    {
        result += s;
        concatenate_impl<Rest...>::concatenate(result, std::forward<Rest>(rest)...);
    }
};

} // namespace detail

template <typename... Strings>
std::string concatenate(Strings &&...strings)
{
    std::string result;
    result.reserve(detail::concatenate_impl<Strings...>::size(std::forward<Strings>(strings)...));
    detail::concatenate_impl<Strings...>::concatenate(result, std::forward<Strings>(strings)...);
    return result;
}

} // namespace util

} // namespace pf

#endif // __PROXYFABRIC_UTIL_MACROS_HPP__
