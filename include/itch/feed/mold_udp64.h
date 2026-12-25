#ifndef ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_H
#define ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_H

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

#include <itch/feed/byte_buffer.h>

namespace itch {

using MoldUdp64Session = std::array<std::byte, 10>;
inline constexpr std::size_t mold_udp64_header_size{ 20 };
inline constexpr std::uint16_t mold_udp64_end_of_session{ 0xffff };

struct MoldUdp64Packet
{
    MoldUdp64Session session;
    std::uint64_t sequence;
    std::uint16_t count;
    ByteBuffer message_blocks;
};

MoldUdp64Session make_mold_udp64_session(std::string_view name);
MoldUdp64Packet decode_mold_udp64_packet(ByteBuffer datagram);

struct MoldUdp64Request
{
    MoldUdp64Session session;
    std::uint64_t sequence;
    std::uint16_t count;
};

std::array<std::byte, mold_udp64_header_size> encode_mold_udp64_request(const MoldUdp64Request& request);
std::optional<MoldUdp64Request> decode_mold_udp64_request(ByteBuffer datagram);

struct MulticastEndpoint
{
    std::string group;
    std::uint16_t port{};
    std::string interface_address{ "0.0.0.0" };
};

struct MoldUdp64RequestServer
{
    std::string address;
    std::uint16_t port{};
};

struct MoldUdp64RecoveryStats
{
    std::size_t requests_sent{};
    std::size_t messages_recovered{};
    // From detecting a gap until all messages through the highest observed sequence are applied.
    std::optional<std::chrono::nanoseconds> last_recovery_latency{};
};

class MoldUdp64Receiver
{
public:
    // Port zero binds an available port. Construct the receiver before starting the sender.
    explicit MoldUdp64Receiver(
        const MulticastEndpoint& endpoint,
        std::chrono::milliseconds timeout = std::chrono::seconds{ 10 }
    );
    ~MoldUdp64Receiver();

    [[nodiscard]] std::uint16_t port() const;
    void recover_from(const MoldUdp64RequestServer& server);

    // Consumes one complete session from sequence 1. Payload views are valid during the callback.
    MoldUdp64RecoveryStats receive(
        const std::function<void(ByteBuffer)>& visit,
        std::optional<MoldUdp64Session> expected_session = std::nullopt
    );

private:
    class Socket;
    std::unique_ptr<Socket> m_socket;
    std::chrono::milliseconds m_timeout;
};

struct MoldUdp64SendOptions
{
    std::chrono::microseconds packet_delay{};
    std::size_t drop_packet{}; // One-based data packet number. Zero sends every packet.
    std::stop_token stop_after_session{}; // Ends the post-session re-request window early.
};

class MoldUdp64Sender
{
public:
    static constexpr std::size_t packet_size_limit{ 1'400 };
    static constexpr std::size_t replay_cache_capacity{ 16 * 1024 * 1024 };

    // A request port of zero binds an available unicast port.
    explicit MoldUdp64Sender(const MulticastEndpoint& endpoint, std::optional<std::uint16_t> request_port = std::nullopt);
    ~MoldUdp64Sender();

    [[nodiscard]] std::optional<std::uint16_t> request_port() const;
    void send(std::istream& input, const MoldUdp64Session& session, MoldUdp64SendOptions options = {});

private:
    class Sockets;
    std::unique_ptr<Sockets> m_sockets;
};

void send_mold_udp64(
    std::istream& input,
    const MulticastEndpoint& endpoint,
    const MoldUdp64Session& session,
    std::chrono::microseconds packet_delay = {}
);

} // namespace itch

#endif // ITCH_REPLAY_ORDERBOOK_MOLD_UDP64_H
