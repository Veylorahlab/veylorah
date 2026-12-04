// Copyright (c) 2006-2013, Andrey N. Sabelnikov, www.sabelnikov.net
// All rights reserved.
// 
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
// * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
// * Redistributions in binary form must reproduce the above copyright
// notice, this list of conditions and the following disclaimer in the
// documentation and/or other materials provided with the distribution.
// * Neither the name of the Andrey N. Sabelnikov nor the
// names of its contributors may be used to endorse or promote products
// derived from this software without specific prior written permission.
// 
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
// ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER  BE LIABLE FOR ANY
// DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
// (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
// LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
// ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
// 




#ifndef _HTTP_SERVER_H_
#define _HTTP_SERVER_H_

#include <algorithm>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/optional/optional.hpp>
#include <string>
#include <unordered_map>
#include "net_utils_base.h"
#include "http_auth.h"
#include "http_host_check.h"
#include "http_base.h"
#include "syncobj.h"

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "net.http"

namespace epee
{
namespace net_utils
{
	namespace http
	{


		/************************************************************************/
		/*                                                                      */
		/************************************************************************/
		struct http_server_config
		{
			std::string m_folder;
			std::vector<std::string> m_access_control_origins;
			//! Set when every address the server listens on is a loopback address.
			bool m_local_only{false};
			std::unordered_map<std::string, std::size_t> m_connections;
			boost::optional<login> m_user;
			size_t m_max_content_length{std::numeric_limits<size_t>::max()};
			std::size_t m_connection_count{0};
			std::size_t m_max_public_ip_connections{3};
			std::size_t m_max_private_ip_connections{25};
			std::size_t m_max_connections{100};
			critical_section m_lock;

			template<typename T>
			static bool after_init_connection(const std::shared_ptr<T>& self)
			{
				if (!self)
					return false;
				return self->m_protocol_handler.after_init_connection();
			}
		};

		// RPC limits groupable IPv6 clients by /64 to avoid per-address limit bypasses.
		std::string get_rpc_connection_limit_key(const net_utils::network_address& address);

		/************************************************************************/
		/*                                                                      */
		/************************************************************************/
		template<class t_connection_context  = net_utils::connection_context_base>
		class simple_http_connection_handler
		{
		public:
			typedef t_connection_context connection_context;//t_connection_context net_utils::connection_context_base connection_context;
			typedef http_server_config config_type;

			simple_http_connection_handler(i_service_endpoint* psnd_hndlr, config_type& config, t_connection_context& conn_context);
			virtual ~simple_http_connection_handler();

			bool release_protocol()
			{
				return true;
			}

			virtual bool thread_init()
			{
				return true;
			}

			virtual bool thread_deinit()
			{
				return true;
			}

			bool after_init_connection();

			virtual bool handle_recv(const void* ptr, size_t cb);
			virtual boost::optional<http_response_info> handle_request_header(const http::http_request_info& query_info);
			virtual bool handle_request(const http::http_request_info& query_info, http_response_info& response);

		private:
			enum machine_state{
				http_state_retriving_comand_line,
				http_state_retriving_header,
				http_state_retriving_body,
				http_state_connection_close,
				http_state_error
			};

			enum body_transfer_type{
				http_body_transfer_chunked,
				http_body_transfer_measure,//mean "Content-Length" valid
				http_body_transfer_chunked_instead_measure, 
				http_body_transfer_connection_close,
				http_body_transfer_multipart,
				http_body_transfer_undefined
			};

			bool handle_buff_in(std::string& buf);

			bool analize_cached_request_header_and_invoke_state(size_t pos);

			bool handle_invoke_query_line();
			bool parse_cached_header(http_header_info& body_info, const std::string& m_cache_to_process, size_t pos);
			std::string::size_type match_end_of_header(const std::string& buf);
			bool get_len_from_content_lenght(const std::string& str, size_t& len);
			bool handle_retriving_query_body();
			bool handle_query_measure();
			bool set_ready_state();
			bool slash_to_back_slash(std::string& str);
			std::string get_file_mime_tipe(const std::string& path);
			std::string get_response_header(const http_response_info& response);

			//major function 
			inline bool handle_request_and_send_response(const http::http_request_info& query_info);
			inline void send_response(const http::http_request_info& query_info, const http_response_info& response);


			std::string get_not_found_response_body(const std::string& URI);

			std::string m_root_path;
			std::string m_cache;
			machine_state m_state;
			body_transfer_type m_body_transfer_type;
			bool m_is_stop_handling;
			bool m_discard_body;
			http::http_request_info m_query_info;
			size_t m_len_summary, m_len_remain;
			config_type& m_config;
			bool m_want_close;
			size_t m_newlines;
			size_t m_bytes_read;
		protected:
			i_service_endpoint* m_psnd_hndlr; 
			t_connection_context& m_conn_context;
			bool m_initialized;
		};

		template<class t_connection_context>
		struct i_http_server_handler
		{
			virtual ~i_http_server_handler(){}
			virtual bool handle_http_request(const http_request_info& query_info,
																						 http_response_info& response,
																						 t_connection_context& m_conn_context) = 0;
			virtual bool init_server_thread(){return true;}
			virtual bool deinit_server_thread(){return true;}
		};

		template<class t_connection_context>
		struct custum_handler_config: public http_server_config
		{
			i_http_server_handler<t_connection_context>* m_phandler;
			std::function<void(size_t, uint8_t*)> rng;
		};

		/************************************************************************/
		/*                                                                      */
		/************************************************************************/

		template<class t_connection_context = net_utils::connection_context_base>
		class http_custom_handler: public simple_http_connection_handler<t_connection_context>
		{
		public:
			typedef custum_handler_config<t_connection_context> config_type;
			
			http_custom_handler(i_service_endpoint* psnd_hndlr, config_type& config, t_connection_context& conn_context)
				: simple_http_connection_handler<t_connection_context>(psnd_hndlr, config, conn_context),
					m_config(config),
					m_auth(m_config.m_user ? http_server_auth{*m_config.m_user, config.rng} : http_server_auth{})
			{}
			inline bool handle_request(const http_request_info& query_info, http_response_info& response)
			{
				CHECK_AND_ASSERT_MES(m_config.m_phandler, false, "m_config.m_phandler is NULL!!!!");

				//fill with default values
				response.m_mime_tipe = "text/plain";
				response.m_response_code = 200;
				response.m_response_comment = "OK";
				response.m_body.clear();

				return m_config.m_phandler->handle_http_request(query_info, response, this->m_conn_context);
			}
			//! \return True if a web page on another site made the browser send this request.
			bool is_cross_site_browser_request(const http_request_info& query_info) const
			{
				const auto& allowed = m_config.m_access_control_origins; // kept sorted
				if (std::binary_search(allowed.begin(), allowed.end(), "*"))
					return false; // the operator allows every origin

				// A browser names the page's origin on every cross-site POST and scripted request.
				const std::string& origin = query_info.m_header_info.m_origin;
				if (!origin.empty())
					return !std::binary_search(allowed.begin(), allowed.end(), origin);

				// A plain cross-site GET, such as an image or a link, carries no Origin. Current
				// browsers still label it with Sec-Fetch-Site. "none" is the user typing the address.
				// This server serves no pages of its own, so nothing else is expected from a browser.
				for (const auto& field : query_info.m_header_info.m_etc_fields)
				{
					if (boost::iequals(field.first, "Sec-Fetch-Site"))
						return !boost::iequals(field.second, "none");
				}
				return false; // not a browser: command line tools, wallets, pool software
			}
			//! \return True if this server listens on this machine only and the request was sent
			//!   to it under some other name. See `is_foreign_host_request`.
			bool is_request_for_foreign_host(const http_request_info& query_info) const
			{
				return m_config.m_local_only &&
					is_foreign_host_request(query_info.m_header_info.m_host, m_config.m_access_control_origins);
			}
			boost::optional<http_response_info> handle_request_header(const http_request_info& query_info) override
			{
				// Refuse before authentication and before the body is read or any handler runs.
				if (is_cross_site_browser_request(query_info) || is_request_for_foreign_host(query_info))
				{
					http_response_info response{};
					response.m_response_code = 403;
					response.m_response_comment = "Forbidden";
					return response;
				}
				// OPTIONS is handled by the base class without authentication.
				if (query_info.m_http_method == http::http_method_options)
					return simple_http_connection_handler<t_connection_context>::handle_request_header(query_info);
				// Digest authentication uses request headers only, so check it before retaining the body.
				return m_auth.get_response(query_info);
			}

			virtual bool thread_init()
			{
				return m_config.m_phandler->init_server_thread();
			}
	
			virtual bool thread_deinit()
			{
				return m_config.m_phandler->deinit_server_thread();
			}
			void handle_qued_callback()
			{}

		private:
			//simple_http_connection_handler::config_type m_stub_config;
			config_type& m_config;
			http_server_auth m_auth;
		};
	}
}
}

#include "http_protocol_handler.inl"

#endif //_HTTP_SERVER_H_
