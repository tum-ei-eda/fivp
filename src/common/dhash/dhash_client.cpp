// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file dhash_client.cpp
/// @note code heavily influenced by boost::asio example for daytime server tutorials:
///       https://www.boost.org/doc/libs/1_78_0/doc/html/boost_asio/tutorial.html
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "dhash/dhash_client.hpp"

#include <ctime>
#include <iostream>
#include <string>
#include <boost/bind/bind.hpp>
#include <boost/shared_ptr.hpp>
#include <boost/enable_shared_from_this.hpp>
#include <boost/asio.hpp>

using boost::asio::ip::tcp;

namespace dhash
{

} // namespace dhash