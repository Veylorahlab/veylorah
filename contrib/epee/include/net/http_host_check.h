// Copyright (c) 2026, The Veylorah Project
//
// Checks on the Host header of requests to an HTTP server that listens on this machine only.

#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>
#include <boost/utility/string_ref.hpp>

namespace epee
{
namespace net_utils
{
namespace http
{
	//! \return The host part of a `Host` header value or of an origin, lower-cased, without a
	//!   scheme, port, IPv6 brackets or trailing dot. Empty if `value` has no usable host.
	inline std::string host_name_of(const boost::string_ref input)
	{
		std::string value{input.data(), input.size()};
		const std::size_t scheme = value.find("://");
		if (scheme != std::string::npos)
			value.erase(0, scheme + 3);

		std::string host;
		if (!value.empty() && value.front() == '[')
		{
			const std::size_t close = value.find(']');
			if (close == std::string::npos)
				return {};
			host = value.substr(1, close - 1);
		}
		else
		{
			const std::size_t colon = value.find(':');
			// more than one colon without brackets is not a host:port pair
			if (colon != std::string::npos && value.find(':', colon + 1) != std::string::npos)
				return {};
			host = value.substr(0, colon);
		}

		if (!host.empty() && host.back() == '.')
			host.pop_back();
		for (char& c : host)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		for (const char c : host)
		{
			const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':';
			if (!ok)
				return {};
		}
		return host;
	}

	//! \return True if `address` is a literal loopback address (127.0.0.0/8 or ::1).
	inline bool is_loopback_literal(const std::string& address)
	{
		boost::system::error_code ec;
		const boost::asio::ip::address parsed = boost::asio::ip::make_address(address, ec);
		return !ec && parsed.is_loopback();
	}

	//! \return True if a `Host` header names this machine itself: `localhost` or a loopback address.
	inline bool is_local_host_header(const boost::string_ref host_header)
	{
		const std::string host = host_name_of(host_header);
		return !host.empty() && (host == "localhost" || is_loopback_literal(host));
	}

	/*!
	 * A server that listens only on this machine is reached as `localhost` or by a loopback
	 * address. A browser can be led to send it a request under another site's name, and such a
	 * request looks like that site's own, so the usual cross-site checks do not see it. The name
	 * the request was sent to is the one thing that still gives it away.
	 *
	 * \param host_header  value of the request's `Host` header; may be empty
	 * \param allowed_origins  origins the operator allows; their hosts are accepted too, and
	 *   `*` accepts every host
	 * \return True if the request must be refused.
	 */
	inline bool is_foreign_host_request(const boost::string_ref host_header, const std::vector<std::string>& allowed_origins)
	{
		// Browsers always send Host. A client that leaves it out is not one.
		if (host_header.empty())
			return false;
		if (is_local_host_header(host_header))
			return false;

		const std::string host = host_name_of(host_header);
		for (const std::string& origin : allowed_origins)
		{
			if (origin == "*")
				return false;
			if (!host.empty() && host_name_of(origin) == host)
				return false;
		}
		return true;
	}
}
}
}
