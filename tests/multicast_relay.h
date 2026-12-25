#ifndef ITCH_REPLAY_ORDERBOOK_TEST_MULTICAST_RELAY_H
#define ITCH_REPLAY_ORDERBOOK_TEST_MULTICAST_RELAY_H

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <array>
#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <itch/feed/mold_udp64.h>

namespace itch::test {

// Keep a MoldUdp64Receiver alive while using the relay, including during Winsock calls.
class MulticastRelay
{
public:
    MulticastRelay(const char* upstream_group, const MulticastEndpoint& downstream)
        : m_destination{ address(downstream.group.c_str(), downstream.port) }
    {
        const auto group{ address(upstream_group, 0) };
        const auto loopback{ address("127.0.0.1", 0).sin_addr };
        const ip_mreq membership{ group.sin_addr, loopback };
        auto bound{ group };
#ifdef _WIN32
        bound.sin_addr.s_addr = htonl(INADDR_ANY);
        const DWORD timeout{ 3000 };
#else
        const timeval timeout{ 3, 0 };
#endif
        if (bind(m_upstream.handle, reinterpret_cast<const sockaddr*>(&bound), sizeof(bound)) != 0) {
            throw_socket_error("Could not bind multicast relay");
        }
        set_option(m_upstream, IPPROTO_IP, IP_ADD_MEMBERSHIP, membership);
        set_option(m_upstream, SOL_SOCKET, SO_RCVTIMEO, timeout);
        set_option(m_downstream, IPPROTO_IP, IP_MULTICAST_IF, loopback);
    }

    [[nodiscard]] std::uint16_t upstream_port() const
    {
        sockaddr_in bound{};
        SocketLength length{ sizeof(bound) };
        if (getsockname(m_upstream.handle, reinterpret_cast<sockaddr*>(&bound), &length) != 0) {
            throw_socket_error("Could not read multicast relay port");
        }
        return ntohs(bound.sin_port);
    }

    [[nodiscard]] std::vector<std::byte> receive() const
    {
        std::array<std::byte, 65'507> buffer;
        const auto size{ recv(m_upstream.handle, reinterpret_cast<char*>(buffer.data()), static_cast<IoSize>(buffer.size()), 0) };
        if (size < 0) {
            throw_socket_error("Could not receive multicast relay datagram");
        }
        return { buffer.begin(), buffer.begin() + size };
    }

    void forward(const ByteBuffer datagram) const
    {
        const auto size{ sendto(
            m_downstream.handle, reinterpret_cast<const char*>(datagram.data()), static_cast<IoSize>(datagram.size()), 0,
            reinterpret_cast<const sockaddr*>(&m_destination), sizeof(m_destination)
        ) };
        if (size < 0) {
            throw_socket_error("Could not forward multicast relay datagram");
        }
        if (static_cast<std::size_t>(size) != datagram.size()) {
            throw std::runtime_error{ "Incomplete multicast relay datagram send" };
        }
    }

private:
#ifdef _WIN32
    using NativeSocket = SOCKET;
    using SocketLength = int;
    using IoSize = int;
    static constexpr auto invalid_socket{ INVALID_SOCKET };
#else
    using NativeSocket = int;
    using SocketLength = socklen_t;
    using IoSize = std::size_t;
    static constexpr NativeSocket invalid_socket{ -1 };
#endif

    struct Socket
    {
        NativeSocket handle{ socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) };

        Socket()
        {
            if (handle == invalid_socket) {
                throw_socket_error("Could not open multicast relay socket");
            }
        }
        ~Socket()
        {
#ifdef _WIN32
            closesocket(handle);
#else
            close(handle);
#endif
        }

        Socket(const Socket&) = delete;
        Socket& operator=(const Socket&) = delete;
    };

    static sockaddr_in address(const char* ip, const std::uint16_t port)
    {
        sockaddr_in result{};
        result.sin_family = AF_INET;
        result.sin_port = htons(port);
        if (inet_pton(AF_INET, ip, &result.sin_addr) != 1) {
            throw std::invalid_argument{ "Invalid multicast relay IPv4 address" };
        }
        return result;
    }

    template <typename Value>
    static void set_option(const Socket& socket, const int level, const int name, const Value& value)
    {
        if (setsockopt(socket.handle, level, name, reinterpret_cast<const char*>(&value), sizeof(value)) != 0) {
            throw_socket_error("Could not set multicast relay socket option");
        }
    }

    [[noreturn]] static void throw_socket_error(const char* operation)
    {
#ifdef _WIN32
        const auto error{ WSAGetLastError() };
#else
        const auto error{ errno };
#endif
        throw std::system_error{ error, std::system_category(), operation };
    }

    Socket m_upstream;
    Socket m_downstream;
    sockaddr_in m_destination;
};

} // namespace itch::test

#endif // ITCH_REPLAY_ORDERBOOK_TEST_MULTICAST_RELAY_H
