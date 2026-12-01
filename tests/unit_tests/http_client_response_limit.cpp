// Copyright (c) 2026, The Veylorah Project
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

#include "gtest/gtest.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio.hpp>

#include "net/http_client.h"

namespace
{
  //! Accepts one connection at a time and answers every request with `response`.
  class canned_http_server
  {
  public:
    explicit canned_http_server(std::string response)
      : canned_http_server(std::vector<std::string>{std::move(response)})
    {}

    //! Sends the response in the given pieces, one write each.
    explicit canned_http_server(std::vector<std::string> response)
      : m_response(std::move(response)),
        m_io(),
        m_acceptor(m_io, boost::asio::ip::tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0)),
        m_stop(false),
        m_thread([this]() { run(); })
    {}

    ~canned_http_server()
    {
      m_stop = true;
      boost::system::error_code ec;
      // wake the blocking accept
      boost::asio::ip::tcp::socket poke(m_io);
      poke.connect(m_acceptor.local_endpoint(), ec);
      m_thread.join();
    }

    std::string port() const { return std::to_string(m_acceptor.local_endpoint().port()); }

  private:
    void run()
    {
      while (!m_stop)
      {
        boost::system::error_code ec;
        boost::asio::ip::tcp::socket socket(m_io);
        m_acceptor.accept(socket, ec);
        if (ec || m_stop)
          continue;
        boost::asio::streambuf request;
        boost::asio::read_until(socket, request, "\r\n\r\n", ec);
        if (ec)
          continue;
        for (const std::string &piece : m_response)
        {
          boost::asio::write(socket, boost::asio::buffer(piece), ec);
          if (ec)
            break;
          // let the client see this piece on its own
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        socket.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ec);
      }
    }

    const std::vector<std::string> m_response;
    boost::asio::io_context m_io;
    boost::asio::ip::tcp::acceptor m_acceptor;
    std::atomic<bool> m_stop;
    std::thread m_thread;
  };

  std::string with_content_length(const std::string &body)
  {
    return "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  }

  std::string chunked(const std::string &body, const std::size_t chunk)
  {
    std::string out = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nTransfer-Encoding: chunked\r\n\r\n";
    for (std::size_t i = 0; i < body.size(); i += chunk)
    {
      const std::string piece = body.substr(i, chunk);
      char head[32];
      snprintf(head, sizeof(head), "%zx\r\n", piece.size());
      out += head + piece + "\r\n";
    }
    out += "0\r\n\r\n";
    return out;
  }

  //! \return True iff the request succeeded; `body` is then the response body.
  bool fetch_fragments(const std::vector<std::string> &response, const std::uint64_t limit, std::string &body)
  {
    canned_http_server server(response);
    epee::net_utils::http::http_simple_client client;
    client.set_server("127.0.0.1", server.port(), boost::none, epee::net_utils::ssl_support_t::e_ssl_support_disabled);
    client.set_max_response_body_size(limit);
    const epee::net_utils::http::http_response_info *info = nullptr;
    const bool ok = client.invoke_get("/", std::chrono::seconds(10), std::string(), &info);
    if (ok && info)
      body = info->m_body;
    client.disconnect();
    return ok;
  }

  //! \return True iff the request succeeded; `body` is then the response body.
  bool fetch(const std::string &response, const std::uint64_t limit, std::string &body)
  {
    return fetch_fragments({response}, limit, body);
  }
}

TEST(http_client_response_limit, no_limit_by_default)
{
  const std::string payload(200000, 'a');
  std::string body;
  EXPECT_TRUE(fetch(with_content_length(payload), 0, body));
  EXPECT_EQ(payload, body);
  EXPECT_TRUE(fetch(chunked(payload, 4096), 0, body));
  EXPECT_EQ(payload, body);
}

TEST(http_client_response_limit, body_at_the_limit_is_accepted)
{
  const std::string payload(100000, 'b');
  std::string body;
  EXPECT_TRUE(fetch(with_content_length(payload), payload.size(), body));
  EXPECT_EQ(payload, body);
  EXPECT_TRUE(fetch(chunked(payload, 1000), payload.size(), body));
  EXPECT_EQ(payload, body);
}

TEST(http_client_response_limit, content_length_over_the_limit_is_refused)
{
  const std::string payload(100001, 'c');
  std::string body;
  EXPECT_FALSE(fetch(with_content_length(payload), 100000, body));
  // a declared length far beyond what is sent must be refused from the header alone
  EXPECT_FALSE(fetch("HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\nxx", 100000, body));
}

TEST(http_client_response_limit, chunked_over_the_limit_is_refused)
{
  const std::string payload(100001, 'd');
  std::string body;
  EXPECT_FALSE(fetch(chunked(payload, 1000), 100000, body));
  EXPECT_FALSE(fetch(chunked(std::string(1000000, 'd'), 65536), 100000, body));
}

TEST(http_client_response_limit, endless_header_is_refused)
{
  // a header that is never terminated, larger than any real one
  std::string response = "HTTP/1.1 200 OK\r\n";
  while (response.size() < 2 * HTTP_CLIENT_MAX_HEADER_BYTES)
    response += "X-Padding: " + std::string(1000, 'p') + "\r\n";
  std::string body;
  EXPECT_FALSE(fetch(response, 0, body));

  // an ordinary header just under the limit still works
  std::string ok = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n";
  while (ok.size() < HTTP_CLIENT_MAX_HEADER_BYTES - 2100)
    ok += "X-Padding: " + std::string(1000, 'p') + "\r\n";
  ok += "Content-Length: 2\r\n\r\nhi";
  EXPECT_TRUE(fetch(ok, 0, body));
  EXPECT_EQ("hi", body);
}

TEST(http_client_response_limit, endless_chunk_size_line_is_refused)
{
  const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nTransfer-Encoding: chunked\r\n\r\n";
  std::string body;
  // a chunk-size line of zeros that never ends
  EXPECT_FALSE(fetch(head + std::string(100000, '0'), 0, body));
  // a normal chunked response is unaffected
  const std::string payload(50000, 'c');
  EXPECT_TRUE(fetch(chunked(payload, 4096), 0, body));
  EXPECT_EQ(payload, body);
}

TEST(http_client_response_limit, fragmented_framing_is_accepted)
{
  // a header and chunk framing split across reads at awkward places
  std::string body;
  EXPECT_TRUE(fetch_fragments({"HTTP/1.1 200 OK\r\nContent-Len", "gth: 5\r\n\r\nhe", "llo"}, 0, body));
  EXPECT_EQ("hello", body);

  body.clear();
  EXPECT_TRUE(fetch_fragments({"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", "5\r", "\nhello\r\n0\r", "\n\r\n"}, 0, body));
  EXPECT_EQ("hello", body);
}

TEST(http_client_response_limit, oversized_fragmented_header_is_refused)
{
  std::string body;
  EXPECT_FALSE(fetch_fragments({"HTTP/1.1 200 OK\r\nX-Test: ", std::string(1024 * 1024, 'h')}, 0, body));
}

TEST(http_client_response_limit, endless_chunk_terminator_is_refused)
{
  // after the last chunk, carriage returns that never complete the terminator
  const std::string head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  std::string body;
  EXPECT_FALSE(fetch_fragments({head + "0\r\n", std::string(64 * 1024, '\r')}, 0, body));
  EXPECT_FALSE(fetch_fragments({head, std::string(64 * 1024 + 1, 'f')}, 0, body));
}
