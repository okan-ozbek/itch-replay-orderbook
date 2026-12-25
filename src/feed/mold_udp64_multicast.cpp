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

#include <itch/feed/mold_udp64.h>

#include <algorithm>
#include <cerrno>
#include <format>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <thread>

#include <itch/feed/binary_reader.h>

namespace itch {

namespace {

constexpr std::size_t udp_payload_limit{ 65'507 };
constexpr std::size_t replay_packet_limit{ 1'400 };

#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
constexpr auto invalid_socket{ INVALID_SOCKET };

class Winsock
{
public:
    Winsock()
    {
        WSADATA data{};
        if (const auto error{ WSAStartup(MAKEWORD(2, 2), &data) }; error != 0) {
            throw std::system_error{ error, std::system_category(), "Could not initialize Winsock" };
        }
    }

    ~Winsock() { WSACleanup(); }
};

int socket_error() { return WSAGetLastError(); }
bool receive_timed_out(const int error) { return error == WSAETIMEDOUT; }
#else
using NativeSocket = int;
using SocketLength = socklen_t;
constexpr NativeSocket invalid_socket{ -1 };

int socket_error() { return errno; }
bool receive_timed_out(const int error) { return error == EAGAIN || error == EWOULDBLOCK; }
#endif

[[noreturn]] void throw_socket_error(const char* operation)
{
    throw std::system_error{ socket_error(), std::system_category(), operation };
}

class UdpSocket
{
public:
    UdpSocket()
        : m_handle{ socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) }
    {
        if (m_handle == invalid_socket) {
            throw_socket_error("Could not open IPv4 UDP socket");
        }
    }

    ~UdpSocket()
    {
#ifdef _WIN32
        closesocket(m_handle);
#else
        close(m_handle);
#endif
    }

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    template <typename Value>
    void set_option(const int level, const int name, const Value& value, const char* operation) const
    {
        if (setsockopt(m_handle, level, name, reinterpret_cast<const char*>(&value), sizeof(value)) != 0) {
            throw_socket_error(operation);
        }
    }

    void bind_to(const sockaddr_in& address) const
    {
        if (bind(m_handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            throw_socket_error("Could not bind multicast receiver");
        }
    }

    std::uint16_t port() const
    {
        sockaddr_in address{};
        SocketLength length{ sizeof(address) };
        if (getsockname(m_handle, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
            throw_socket_error("Could not read multicast receiver port");
        }
        return ntohs(address.sin_port);
    }

    ByteBuffer receive(const std::span<std::byte> buffer) const
    {
        while (true) {
            const auto size{ recv(m_handle, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0) };
            if (size >= 0) {
                return buffer.first(static_cast<std::size_t>(size));
            }

            const auto error{ socket_error() };
#ifndef _WIN32
            if (error == EINTR) {
                continue;
            }
#endif
            if (receive_timed_out(error)) {
                throw std::runtime_error{ "Timed out waiting for a MoldUDP64 packet" };
            }
            throw std::system_error{ error, std::system_category(), "Could not receive multicast datagram" };
        }
    }

    void send(const sockaddr_in& destination, const ByteBuffer packet) const
    {
        const auto size{ sendto(
            m_handle, reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()), 0,
            reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)
        ) };
        if (size < 0) {
            throw_socket_error("Could not send multicast datagram");
        }
        if (static_cast<std::size_t>(size) != packet.size()) {
            throw std::runtime_error{ "Incomplete multicast datagram send" };
        }
    }

private:
#ifdef _WIN32
    Winsock m_winsock;
#endif
    NativeSocket m_handle;
};

in_addr parse_ipv4(const std::string& address)
{
    in_addr result{};
    if (inet_pton(AF_INET, address.c_str(), &result) != 1) {
        throw std::invalid_argument{ std::format("Invalid IPv4 address '{}'", address) };
    }
    return result;
}

in_addr parse_multicast_group(const std::string& group)
{
    const auto address{ parse_ipv4(group) };
    if ((ntohl(address.s_addr) >> 28) != 0xe) {
        throw std::invalid_argument{ std::format("'{}' is outside the IPv4 multicast range", group) };
    }
    return address;
}

sockaddr_in make_address(const in_addr address, const std::uint16_t port)
{
    sockaddr_in result{};
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    result.sin_addr = address;
    return result;
}

void check_sequence_range(const std::uint64_t sequence, const std::uint16_t count)
{
    if (sequence > std::numeric_limits<std::uint64_t>::max() - count) {
        throw std::runtime_error{ "MoldUDP64 message sequence overflow" };
    }
}

void write_big_endian(std::uint64_t value, const std::span<std::byte> bytes)
{
    for (auto byte{ bytes.rbegin() }; byte != bytes.rend(); ++byte) {
        *byte = static_cast<std::byte>(value & 0xff);
        value >>= 8;
    }
}

} // namespace

class MoldUdp64Receiver::Socket : public UdpSocket {};

MoldUdp64Receiver::MoldUdp64Receiver(const MulticastEndpoint& endpoint, const std::chrono::milliseconds timeout)
    : m_socket{ std::make_unique<Socket>() }
{
    if (timeout.count() <= 0 || timeout.count() > std::numeric_limits<int>::max()) {
        throw std::invalid_argument{ "MoldUDP64 receive timeout is out of range" };
    }

    const ip_mreq membership{ parse_multicast_group(endpoint.group), parse_ipv4(endpoint.interface_address) };
    m_socket->set_option(SOL_SOCKET, SO_REUSEADDR, 1, "Could not enable multicast port reuse");
#ifdef _WIN32
    // Winsock controls reception of local multicast on the receiver socket.
    m_socket->set_option(IPPROTO_IP, IP_MULTICAST_LOOP, DWORD{ 1 }, "Could not enable multicast loopback");
    const auto socket_wait{ static_cast<DWORD>(timeout.count()) };
    const auto bind_address{ make_address(in_addr{}, endpoint.port) };
#else
    const timeval socket_wait{
        static_cast<decltype(timeval::tv_sec)>(timeout.count() / 1000),
        static_cast<decltype(timeval::tv_usec)>(timeout.count() % 1000 * 1000)
    };
    const auto bind_address{ make_address(membership.imr_multiaddr, endpoint.port) };
#endif
    m_socket->set_option(SOL_SOCKET, SO_RCVTIMEO, socket_wait, "Could not set multicast receive timeout");
    m_socket->bind_to(bind_address);
    m_socket->set_option(IPPROTO_IP, IP_ADD_MEMBERSHIP, membership, "Could not join IPv4 multicast group");
}

MoldUdp64Receiver::~MoldUdp64Receiver() = default;

std::uint16_t MoldUdp64Receiver::port() const
{
    return m_socket->port();
}

void MoldUdp64Receiver::receive(
    const std::function<void(ByteBuffer)>& visit,
    std::optional<MoldUdp64Session> expected_session
)
{
    std::array<std::byte, udp_payload_limit> buffer;
    std::uint64_t next_sequence{ 1 };

    while (true) {
        const auto packet{ decode_mold_udp64_packet(m_socket->receive(buffer)) };
        if (!expected_session) {
            expected_session = packet.session;
        }
        if (*expected_session != packet.session) {
            throw std::runtime_error{ "Unexpected MoldUDP64 session" };
        }
        if (packet.sequence > next_sequence) {
            throw std::runtime_error{
                std::format("MoldUDP64 sequence gap: expected {}, received {}", next_sequence, packet.sequence)
            };
        }

        if (packet.count == mold_udp64_end_of_session && packet.sequence == next_sequence) {
            return;
        }
        if (packet.count == 0 || packet.count == mold_udp64_end_of_session) {
            continue;
        }

        check_sequence_range(packet.sequence, packet.count);
        const auto end_sequence{ packet.sequence + packet.count };
        if (end_sequence <= next_sequence) {
            continue;
        }

        std::size_t offset{};
        for (auto sequence{ packet.sequence }; sequence < end_sequence; ++sequence) {
            const auto payload{ read_frame(packet.message_blocks, offset) };
            if (sequence >= next_sequence) {
                visit(payload);
            }
        }
        next_sequence = end_sequence;
    }
}

void send_mold_udp64(
    std::istream& input,
    const MulticastEndpoint& endpoint,
    const MoldUdp64Session& session,
    const std::chrono::microseconds packet_delay
)
{
    if (endpoint.port == 0 || packet_delay.count() < 0) {
        throw std::invalid_argument{ "MoldUDP64 sender requires a nonzero port and a nonnegative packet delay" };
    }

    const UdpSocket socket;
    const auto destination{ make_address(parse_multicast_group(endpoint.group), endpoint.port) };
    socket.set_option(IPPROTO_IP, IP_MULTICAST_IF, parse_ipv4(endpoint.interface_address), "Could not set multicast interface");
#ifdef _WIN32
    socket.set_option(IPPROTO_IP, IP_MULTICAST_TTL, DWORD{ 1 }, "Could not set multicast TTL");
#else
    socket.set_option(IPPROTO_IP, IP_MULTICAST_TTL, static_cast<unsigned char>(1), "Could not set multicast TTL");
    socket.set_option(IPPROTO_IP, IP_MULTICAST_LOOP, static_cast<unsigned char>(1), "Could not enable multicast loopback");
#endif

    std::array<std::byte, replay_packet_limit> buffer;
    std::ranges::copy(session, buffer.begin());
    std::uint64_t sequence{ 1 };
    std::uint16_t count{};
    std::size_t used{ mold_udp64_header_size };

    const auto send_packet = [&](const std::uint16_t message_count) {
        write_big_endian(sequence, std::span{ buffer }.subspan(10, 8));
        write_big_endian(message_count, std::span{ buffer }.subspan(18, 2));
        socket.send(destination, ByteBuffer{ buffer }.first(used));
    };

    const auto flush = [&] {
        if (count == 0) {
            return;
        }
        check_sequence_range(sequence, count);
        send_packet(count);
        sequence += count;
        count = 0;
        used = mold_udp64_header_size;
        if (packet_delay.count() > 0) {
            std::this_thread::sleep_for(packet_delay);
        }
    };

    send_packet(0);
    detail::for_each_block_frame(input, [&](const ByteBuffer payload) {
        const auto block_size{ detail::length_prefix_size + payload.size() };
        if (block_size > buffer.size() - mold_udp64_header_size) {
            throw std::runtime_error{ "ITCH message exceeds the MoldUDP64 sender packet size" };
        }
        if (block_size > buffer.size() - used) {
            flush();
        }
        write_big_endian(payload.size(), std::span{ buffer }.subspan(used, detail::length_prefix_size));
        std::ranges::copy(payload, buffer.begin() + used + detail::length_prefix_size);
        used += block_size;
        ++count;
    });
    flush();
    send_packet(mold_udp64_end_of_session);
}

} // namespace itch
