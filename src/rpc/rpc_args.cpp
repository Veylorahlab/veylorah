// Copyright (c) 2014-2024, The Monero Project
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without modification, are
// permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this list of
//    conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice, this list
//    of conditions and the following disclaimer in the documentation and/or other
//    materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its contributors may be
//    used to endorse or promote products derived from this software without specific
//    prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
// THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
// STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
// THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//
#include "rpc_args.h"

#include <boost/algorithm/string.hpp>
#include <boost/asio/ip/address.hpp>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <functional>
#include "common/command_line.h"
#include "common/i18n.h"
#include "file_io_utils.h"
#include "hex.h"
#include "memwipe.h"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cryptonote
{
  namespace
  {
    constexpr std::size_t max_rpc_login_file_size = 4096;

    void wipe_string(std::string& s)
    {
      if (!s.empty())
        memwipe(&s[0], s.size());
      s.clear();
    }

    // Read "username:password" from a file only its owner can read.
    bool read_rpc_login_file(const std::string& path, std::string& login)
    {
      login.clear();
#ifdef _WIN32
      if (!epee::file_io_utils::load_file_to_string(path, login, max_rpc_login_file_size + 1) || login.size() > max_rpc_login_file_size)
      {
        MERROR("Failed to read RPC login file " << path);
        wipe_string(login);
        return false;
      }
#else
      int flags = O_RDONLY;
#ifdef O_CLOEXEC
      flags |= O_CLOEXEC;
#endif
      const int fd = ::open(path.c_str(), flags);
      if (fd < 0)
      {
        MERROR("Failed to open RPC login file " << path << ": " << std::strerror(errno));
        return false;
      }

      const auto fail = [&](const char* reason)
      {
        MERROR(reason << path);
        ::close(fd);
        wipe_string(login);
        return false;
      };

      struct stat file_stat{};
      if (::fstat(fd, &file_stat) != 0 || !S_ISREG(file_stat.st_mode))
        return fail("RPC login file must be a regular file: ");
      if (file_stat.st_uid != ::geteuid() || (file_stat.st_mode & (S_IRWXG | S_IRWXO)) != 0)
        return fail("RPC login file must belong to the user running this program and be closed to everyone else (chmod 600): ");
      if (file_stat.st_size < 0 || static_cast<std::uintmax_t>(file_stat.st_size) > max_rpc_login_file_size)
        return fail("RPC login file is too large: ");

      char buffer[256]{};
      while (login.size() <= max_rpc_login_file_size)
      {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count < 0)
        {
          if (errno == EINTR)
            continue;
          memwipe(buffer, sizeof(buffer));
          return fail("Failed to read RPC login file: ");
        }
        if (count == 0)
          break;
        login.append(buffer, static_cast<std::size_t>(count));
      }
      memwipe(buffer, sizeof(buffer));
      if (login.size() > max_rpc_login_file_size)
        return fail("RPC login file is too large: ");
      ::close(fd);
#endif

      boost::trim_right_if(login, boost::is_any_of("\r\n"));
      if (login.find_first_of("\r\n") != std::string::npos || login.find(':') == std::string::npos || login.front() == ':')
      {
        MERROR("RPC login file must hold exactly one line of the form username:password: " << path);
        wipe_string(login);
        return false;
      }
      return true;
    }

    boost::optional<epee::net_utils::ssl_options_t> do_process_ssl(const boost::program_options::variables_map& vm, const rpc_args::descriptors& arg, const bool any_cert_option)
    {
      bool ssl_required = false;
      epee::net_utils::ssl_options_t ssl_options = epee::net_utils::ssl_support_t::e_ssl_support_enabled;
      if (any_cert_option && command_line::get_arg(vm, arg.rpc_ssl_allow_any_cert))
        ssl_options.verification = epee::net_utils::ssl_verification_t::none;
      else
      {
        std::string ssl_ca_file = command_line::get_arg(vm, arg.rpc_ssl_ca_certificates);
        const std::vector<std::string> ssl_allowed_fingerprints = command_line::get_arg(vm, arg.rpc_ssl_allowed_fingerprints);

        std::vector<std::vector<uint8_t>> allowed_fingerprints{ ssl_allowed_fingerprints.size() };
        std::transform(ssl_allowed_fingerprints.begin(), ssl_allowed_fingerprints.end(), allowed_fingerprints.begin(), epee::from_hex_locale::to_vector);
        for (const auto &fpr: allowed_fingerprints)
        {
          if (fpr.size() != SSL_FINGERPRINT_SIZE)
          {
            MERROR("SHA-256 fingerprint should be " BOOST_PP_STRINGIZE(SSL_FINGERPRINT_SIZE) " bytes long.");
            return boost::none;
          }
        }

        if (!allowed_fingerprints.empty() || !ssl_ca_file.empty())
        {
          ssl_required = true;
          ssl_options = epee::net_utils::ssl_options_t{
            std::move(allowed_fingerprints), std::move(ssl_ca_file)
          };

          if (command_line::get_arg(vm, arg.rpc_ssl_allow_chained))
            ssl_options.verification = epee::net_utils::ssl_verification_t::user_ca;
        }
      }

      // user specified CA file or fingerprints implies enabled SSL by default
      if (!ssl_required && !epee::net_utils::ssl_support_from_string(ssl_options.support, command_line::get_arg(vm, arg.rpc_ssl)))
      {
        MERROR("Invalid argument for " << std::string(arg.rpc_ssl.name));
        return boost::none;
      }

      ssl_options.auth = epee::net_utils::ssl_authentication_t{
        command_line::get_arg(vm, arg.rpc_ssl_private_key), command_line::get_arg(vm, arg.rpc_ssl_certificate)
      };

      return {std::move(ssl_options)};
    }
  } // anonymous

  rpc_args::descriptors::descriptors()
     : rpc_bind_ip({"rpc-bind-ip", rpc_args::tr("Specify IP to bind RPC server"), "127.0.0.1"})
     , rpc_bind_ipv6_address({"rpc-bind-ipv6-address", rpc_args::tr("Specify IPv6 address to bind RPC server"), "::1"})
     , rpc_restricted_bind_ip({"rpc-restricted-bind-ip", rpc_args::tr("Specify IP to bind restricted RPC server"), "127.0.0.1"})
     , rpc_restricted_bind_ipv6_address({"rpc-restricted-bind-ipv6-address", rpc_args::tr("Specify IPv6 address to bind restricted RPC server"), "::1"})
     , rpc_use_ipv6({"rpc-use-ipv6", rpc_args::tr("Allow IPv6 for RPC"), false})
     , rpc_ignore_ipv4({"rpc-ignore-ipv4", rpc_args::tr("Ignore unsuccessful IPv4 bind for RPC"), false})
     , rpc_login({"rpc-login", rpc_args::tr("Specify username[:password] required for RPC server. A password given here can be seen by other users of this machine; prefer --rpc-login-file"), "", true})
     , rpc_login_file({"rpc-login-file", rpc_args::tr("Read username:password required for RPC server from a file only its owner can read"), "", true})
     , confirm_external_bind({"confirm-external-bind", rpc_args::tr("Confirm rpc-bind-ip value is NOT a loopback (local) IP")})
     , rpc_access_control_origins({"rpc-access-control-origins", rpc_args::tr("Specify a comma separated list of origins to allow cross origin resource sharing. When RPC is bound to a loopback address, requests sent under another host name are refused unless that host is in one of these origins"), ""})
     , rpc_ssl({"rpc-ssl", rpc_args::tr("Enable SSL on RPC connections: enabled|disabled|autodetect"), "autodetect"})
     , rpc_ssl_private_key({"rpc-ssl-private-key", rpc_args::tr("Path to a PEM format private key"), ""})
     , rpc_ssl_certificate({"rpc-ssl-certificate", rpc_args::tr("Path to a PEM format certificate"), ""})
     , rpc_ssl_ca_certificates({"rpc-ssl-ca-certificates", rpc_args::tr("Path to file containing concatenated PEM format certificate(s) to replace system CA(s)."), ""})
     , rpc_ssl_allowed_fingerprints({"rpc-ssl-allowed-fingerprints", rpc_args::tr("List of certificate fingerprints to allow")})
     , rpc_ssl_allow_chained({"rpc-ssl-allow-chained", rpc_args::tr("Allow user (via --rpc-ssl-certificates) chain certificates"), false})
     , rpc_ssl_allow_any_cert({"rpc-ssl-allow-any-cert", rpc_args::tr("Allow any peer certificate"), false})
     , disable_rpc_ban({"disable-rpc-ban", rpc_args::tr("Do not ban hosts on RPC errors"), false, false})
  {}

  const char* rpc_args::tr(const char* str) { return i18n_translate(str, "cryptonote::rpc_args"); }

  void rpc_args::init_options(boost::program_options::options_description& desc, const bool any_cert_option)
  {
    const descriptors arg{};
    command_line::add_arg(desc, arg.rpc_bind_ip);
    command_line::add_arg(desc, arg.rpc_bind_ipv6_address);
    command_line::add_arg(desc, arg.rpc_restricted_bind_ip);
    command_line::add_arg(desc, arg.rpc_restricted_bind_ipv6_address);
    command_line::add_arg(desc, arg.rpc_use_ipv6);
    command_line::add_arg(desc, arg.rpc_ignore_ipv4);
    command_line::add_arg(desc, arg.rpc_login);
    command_line::add_arg(desc, arg.rpc_login_file);
    command_line::add_arg(desc, arg.confirm_external_bind);
    command_line::add_arg(desc, arg.rpc_access_control_origins);
    command_line::add_arg(desc, arg.rpc_ssl);
    command_line::add_arg(desc, arg.rpc_ssl_private_key);
    command_line::add_arg(desc, arg.rpc_ssl_certificate);
    command_line::add_arg(desc, arg.rpc_ssl_ca_certificates);
    command_line::add_arg(desc, arg.rpc_ssl_allowed_fingerprints);
    command_line::add_arg(desc, arg.rpc_ssl_allow_chained);
    command_line::add_arg(desc, arg.disable_rpc_ban);
    if (any_cert_option)
      command_line::add_arg(desc, arg.rpc_ssl_allow_any_cert);
  }

  bool rpc_args::get_login_string(const boost::program_options::variables_map& vm, std::string& login)
  {
    const descriptors arg{};
    login.clear();

    const bool has_rpc_arg = command_line::has_arg(vm, arg.rpc_login);
    const bool has_rpc_file = command_line::has_arg(vm, arg.rpc_login_file);
    if (has_rpc_arg && has_rpc_file)
    {
      LOG_ERROR(tr("Cannot specify both --") << arg.rpc_login.name << tr(" and --") << arg.rpc_login_file.name);
      return false;
    }
    if (has_rpc_file)
      return read_rpc_login_file(command_line::get_arg(vm, arg.rpc_login_file), login);
    if (has_rpc_arg)
    {
      login = command_line::get_arg(vm, arg.rpc_login);
      return true;
    }
    const char *env_rpc_login = getenv("RPC_LOGIN");
    if (env_rpc_login != nullptr && strlen(env_rpc_login) > 0)
      login = env_rpc_login;
    return true;
  }

  boost::optional<rpc_args> rpc_args::process(const boost::program_options::variables_map& vm, const bool any_cert_option, const external_bind_policy bind_policy)
  {
    const descriptors arg{};
    rpc_args config{};
    bool external_bind = false; // a listener that will be opened on a non-loopback address
    
    config.bind_ip = command_line::get_arg(vm, arg.rpc_bind_ip);
    config.bind_ipv6_address = command_line::get_arg(vm, arg.rpc_bind_ipv6_address);
    config.restricted_bind_ip = command_line::get_arg(vm, arg.rpc_restricted_bind_ip);
    config.restricted_bind_ipv6_address = command_line::get_arg(vm, arg.rpc_restricted_bind_ipv6_address);
    config.use_ipv6 = command_line::get_arg(vm, arg.rpc_use_ipv6);
    config.require_ipv4 = !command_line::get_arg(vm, arg.rpc_ignore_ipv4);
    config.disable_rpc_ban = command_line::get_arg(vm, arg.disable_rpc_ban);
    if (!config.bind_ip.empty())
    {
      // always parse IP here for error consistency
      boost::system::error_code ec{};
      const auto parsed_ip = boost::asio::ip::make_address(config.bind_ip, ec);
      if (ec)
      {
        LOG_ERROR(tr("Invalid IP address given for --") << arg.rpc_bind_ip.name);
        return boost::none;
      }

      external_bind = !parsed_ip.is_loopback();

      if (!parsed_ip.is_loopback() && !command_line::get_arg(vm, arg.confirm_external_bind))
      {
        LOG_ERROR(
          "--" << arg.rpc_bind_ip.name <<
          tr(" permits inbound unencrypted external connections. Consider SSH tunnel or SSL proxy instead. Override with --") <<
          arg.confirm_external_bind.name
        );
        return boost::none;
      }
    }
    if (!config.bind_ipv6_address.empty())
    {
      // allow square braces, but remove them here if present
      if (config.bind_ipv6_address.find('[') != std::string::npos)
      {
        config.bind_ipv6_address = config.bind_ipv6_address.substr(1, config.bind_ipv6_address.size() - 2);
      }


      // always parse IP here for error consistency
      boost::system::error_code ec{};
      const auto parsed_ip = boost::asio::ip::make_address(config.bind_ipv6_address, ec);
      if (ec)
      {
        LOG_ERROR(tr("Invalid IP address given for --") << arg.rpc_bind_ipv6_address.name);
        return boost::none;
      }

      // the IPv6 address is only listened on with --rpc-use-ipv6
      external_bind = external_bind || (config.use_ipv6 && !parsed_ip.is_loopback());

      if (!parsed_ip.is_loopback() && !command_line::get_arg(vm, arg.confirm_external_bind))
      {
        LOG_ERROR(
          "--" << arg.rpc_bind_ipv6_address.name <<
          tr(" permits inbound unencrypted external connections. Consider SSH tunnel or SSL proxy instead. Override with --") <<
          arg.confirm_external_bind.name
        );
        return boost::none;
      }
    }
    if (!config.restricted_bind_ip.empty())
    {
      // always parse IP here for error consistency
      boost::system::error_code ec{};
      boost::asio::ip::make_address(config.restricted_bind_ip, ec);
      if (ec)
      {
        LOG_ERROR(tr("Invalid IP address given for --") << arg.rpc_restricted_bind_ip.name);
        return boost::none;
      }
    }
    if (!config.restricted_bind_ipv6_address.empty())
    {
      // allow square braces, but remove them here if present
      if (config.restricted_bind_ipv6_address.find('[') != std::string::npos)
      {
        config.restricted_bind_ipv6_address = config.restricted_bind_ipv6_address.substr(1, config.restricted_bind_ipv6_address.size() - 2);
      }

      // always parse IP here for error consistency
      boost::system::error_code ec{};
      boost::asio::ip::make_address(config.restricted_bind_ipv6_address, ec);
      if (ec)
      {
        LOG_ERROR(tr("Invalid IP address given for --") << arg.rpc_restricted_bind_ipv6_address.name);
        return boost::none;
      }
    }

    std::string login_string;
    if (!get_login_string(vm, login_string))
      return boost::none;
    if (!login_string.empty())
    {
      config.login = tools::login::parse(
          std::move(login_string), true, [](bool verify) {
            return tools::password_container::prompt(verify, "RPC server password");
          });

      if (!config.login)
        return boost::none;

      if (config.login->username.empty())
      {
        LOG_ERROR(tr("Username specified with --") << arg.rpc_login.name << tr(" cannot be empty"));
        return boost::none;
      }
    }

    auto access_control_origins_input = command_line::get_arg(vm, arg.rpc_access_control_origins);
    if (!access_control_origins_input.empty())
    {
      std::vector<std::string> access_control_origins;
      boost::split(access_control_origins, access_control_origins_input, boost::is_any_of(","));
      std::for_each(access_control_origins.begin(), access_control_origins.end(), std::bind(&boost::trim<std::string>, std::placeholders::_1, std::locale::classic()));
      config.access_control_origins = std::move(access_control_origins);
    }

    auto ssl_options = do_process_ssl(vm, arg, any_cert_option);
    if (!ssl_options)
      return boost::none;

    // The login (HTTP Digest) proves who sent a request but does not cover its body, so on a
    // plain connection the body can be changed on the way. Autodetect is not enough either: it
    // still accepts a client that does not use TLS.
    if (bind_policy == external_bind_policy::require_ssl && external_bind &&
        ssl_options->support != epee::net_utils::ssl_support_t::e_ssl_support_enabled)
    {
      LOG_ERROR(
        tr("An RPC address other than loopback requires --") << arg.rpc_ssl.name <<
        tr("=enabled, so that requests cannot be read or changed on the network")
      );
      return boost::none;
    }
    config.ssl_options = std::move(*ssl_options);

    return {std::move(config)};
  }

  boost::optional<epee::net_utils::ssl_options_t> rpc_args::process_ssl(const boost::program_options::variables_map& vm, const bool any_cert_option)
  {
    const descriptors arg{};
    return do_process_ssl(vm, arg, any_cert_option);
  }
}
