// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file config.hpp
/// @date 2021-05-27
/// @brief config helper (based on etissvp config, or rather simple ini)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __PROXYFABRIC_UTIL_CONFIG_HPP__
#define __PROXYFABRIC_UTIL_CONFIG_HPP__

#include <string>
#include <unordered_map>
#include <stdexcept>

#include <boost/lexical_cast.hpp>
#include <sstream>
#include <iostream>

#include <SimpleIni.h>

#include "util/macros.hpp"

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for proxyfabric
namespace pf
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief namespace for utility stuff
namespace util
{

/**
 * Represents a configuration consisting of key-value-pairs.
 * Final config values are determined as follows:
 * 1.) Take the default value set with applyDefaults.
 * 2.) Take the value defined by the config file that was loaded.
 * 3.) Take the value that was overwritten in code by "set".
 * Steps 2.) and 3.) can be exchanged or mixed depending on when loadFromFile
 * and set are called.
 *
 * Supported configuration types:
 * - String (std::string): A normal string. All keys are strings. ("hello
 *world")
 * - Integer (int, unsigned int, uint32_t, ...): Any integer value. (15, 0xff)
 * - Float (float, double): Any floating point value. (3.14)
 * - Boolean (bool): False if integer 0 or string "false". Otherwise true.
 **/

class Config
{
  public:
    /// Loads all configs from the given file path. The file must be in INI
    /// format.
    // void loadFromFile(const std::string &path, const std::string& section);
    Config(void) {}
    virtual ~Config(void) {}

    /// Copies every setting from the given config to the returned one, but only
    /// if the key is not contained already.
    Config applyDefaults(const Config &cfg) const;

    // Update this configuration with given config. Overwrite already contained keys
    // but do not create new ones
    void update_existing(const Config &cfg);

    /// Assigns value to specific config.
    template <typename T>
    void set(const std::string &key, const T &value);

    /// Return the value for the given key.
    template <typename T = std::string>
    T get(const std::string &key) const;

    /// Returns a new Config instance that contains all configs at top-level that
    /// start with "key" in this config.
    Config getSubConfig(const std::string &key) const;

    /// Prints all config values to stdout.
    void print() const;

  private:
    std::unordered_map<std::string, std::string> keyToValue_;
    std::string dbgTrace_;
};
typedef enum cast_type
{
    INTEGRAL = 0,
    FLOATING,
    BOOLEAN,
    STRING
} cast_type_t;

template <typename T>
constexpr cast_type_t switch_type()
{
    if (std::is_same<T, bool>::value)
        return BOOLEAN;
    if (std::is_integral<T>::value || std::is_enum<T>::value)
        return INTEGRAL;
    if (std::is_floating_point<T>::value)
        return FLOATING;
    return STRING;
}

// partial templates for constexpr return types
template <typename T, cast_type_t CT>
struct to_T;
template <typename T, cast_type_t CT>
struct from_T;

template <typename T>
void Config::set(const std::string &key, const T &value)
{
    keyToValue_[key] = from_T<T, switch_type<T>()>::make(value);
}

template <typename T>
T Config::get(const std::string &key) const
{
    auto itValue = keyToValue_.find(key);
    if (itValue == keyToValue_.end())
    {
        throw std::runtime_error("Config value '" + dbgTrace_ + key + "' does not exist");
    }
    auto &value = itValue->second;
    return to_T<T, switch_type<T>()>::make(value);
}

template <typename T>
struct from_T<T, INTEGRAL>
{
    static std::string make(const T &value) { return boost::lexical_cast<std::string>(value); }
};
template <typename T>
struct from_T<T, FLOATING>
{
    static std::string make(const T &value) { return boost::lexical_cast<std::string>(value); }
};
template <typename T>
struct from_T<T, BOOLEAN>
{
    static std::string make(const T &value) { return value ? "true" : "false"; }
};
template <typename T>
struct from_T<T, STRING>
{
    static std::string make(const T &value) { return value; }
};

template <typename T2, typename T1>
inline T2 lexical_cast(const T1 &in)
{
    T2 out;
    std::stringstream ss;
    if (in.find("0x") != std::string::npos)
        ss << std::hex;
    ss << in;
    ss >> out;
    return out;
}

template <typename T>
struct to_T<T, INTEGRAL>
{
    static T make(const std::string &value)
    {
        T ret;
        ret = lexical_cast<T>(value);
        return ret;
    }
};
template <typename T>
struct to_T<T, FLOATING>
{
    static T make(const std::string &value) { return lexical_cast<T>(value); }
};
template <typename T>
struct to_T<T, BOOLEAN>
{
    static T make(const std::string &value) { return (T)(value != "0" || value != "false"); }
};
template <typename T>
struct to_T<T, STRING>
{
    static T make(const std::string &value) { return value; }
};

// NAMED TEMPLATES /////////////////////////////////////////////////////////////////////////////////
template <char... chars>
using tstring = std::integer_sequence<char, chars...>;

template <typename T, T... chars>
constexpr tstring<chars...> operator""_tstr()
{
    return {};
}

template <typename>
class SectionConfig;

template <char... elements>
class SectionConfig<tstring<elements...>> : public Config
{
    const char *get_sectioname() const
    {
        static constexpr char str[sizeof...(elements) + 1] = { elements..., '\0' };
        return str;
    }

  public:
    void loadFromFile(const std::string &path)
    {
        CSimpleIni ini(true, true, true);
        if (ini.LoadFile(path.c_str()) < 0)
        {
            throw std::runtime_error(
                concatenate("could not load config file \"", path, "\" for section [", get_sectioname(), "]"));
        }
        CSimpleIni::TNamesDepend keys;
        if (ini.GetAllKeys(get_sectioname(), keys))
        {
            for (const auto &key : keys)
            {
                CSimpleIni::TNamesDepend values;
                if (ini.GetAllValues(get_sectioname(), key.pItem, values))
                {
                    if (values.size() != 1)
                    {
                        throw std::runtime_error("multiple values not allowed for single key");
                    }
                    set(key.pItem, values.front().pItem);
                }
            }
        }
    }
};

} // namespace util

} // namespace pf

#endif // __PROXYFABRIC_UTIL_CONFIG_HPP__
