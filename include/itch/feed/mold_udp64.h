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
#include <stdexcept>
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

struct MoldUdp64SocketStats
{
    int requested_receive_bytes{};
    int granted_receive_bytes{};
    std::uint64_t datagrams{};
    std::optional<std::uint64_t> kernel_drops;
};

enum class MoldUdp64BookState { STALE, RECOVERED, UNRECOVERABLE };

struct MoldUdp64BookStatus
{
    MoldUdp64BookState state;
    std::uint64_t next_expected;
    std::uint64_t observed_through; // Exclusive sequence boundary.
    std::chrono::steady_clock::time_point received_at{};
};

class MoldUdp64GapError : public std::runtime_error
{
public:
    MoldUdp64GapError(std::uint64_t next_expected, std::uint64_t observed_through);

    std::uint64_t next_expected;
    std::uint64_t observed_through;
};

struct MoldUdp64StorageProfile
{
    std::size_t packets_stored{};
    std::size_t heap_allocations{};
    std::size_t bytes_copied{};
    std::chrono::nanoseconds store_time{};
};

struct MoldUdp64RecoveryProfile
{
    std::chrono::nanoseconds request_work{};
    std::chrono::nanoseconds reply_turnaround{};
    std::size_t matched_replies{};
    std::size_t peak_requests_in_flight{};
    std::size_t retries_sent{};
    std::chrono::nanoseconds socket_wait{};
    std::chrono::nanoseconds book_catch_up{};
    MoldUdp64StorageProfile pending_packets;
};

enum class MoldUdp64PacketStorage { HEAP, RING };

struct MoldUdp64RecoveryOptions
{
    static constexpr std::size_t max_request_window{ 4 };
    std::size_t request_window{ 1 };
    MoldUdp64PacketStorage storage{ MoldUdp64PacketStorage::HEAP };
    MoldUdp64RecoveryProfile* profile{};
    bool multi_reply{}; // The re-request server supports the multi-datagram extension.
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
        std::chrono::milliseconds timeout = std::chrono::seconds{ 10 },
        int receive_buffer_bytes = 4 * 1024 * 1024
    );
    ~MoldUdp64Receiver();

    [[nodiscard]] std::uint16_t port() const;
    [[nodiscard]] MoldUdp64SocketStats multicast_stats() const;
    [[nodiscard]] std::optional<MoldUdp64SocketStats> backup_stats() const;
    [[nodiscard]] std::optional<MoldUdp64SocketStats> recovery_socket_stats() const;
    std::uint16_t add_backup_feed(const MulticastEndpoint& endpoint);
    // Keep an optional profile alive through receive(), which resets and fills it.
    void recover_from(const MoldUdp64RequestServer& server, MoldUdp64RecoveryOptions options = {});

    // Consumes one complete session from sequence 1. Payload views are valid during the callback.
    MoldUdp64RecoveryStats receive(
        const std::function<void(ByteBuffer)>& visit,
        std::optional<MoldUdp64Session> expected_session = std::nullopt,
        const std::function<void(MoldUdp64BookStatus)>& observe_status = {}
    );

    MoldUdp64RecoveryStats receive_timed(
        const std::function<void(ByteBuffer, std::chrono::steady_clock::time_point)>& visit,
        std::optional<MoldUdp64Session> expected_session = std::nullopt,
        const std::function<void(MoldUdp64BookStatus)>& observe_status = {}
    );

private:
    class Socket;
    std::unique_ptr<Socket> m_socket;
    std::chrono::milliseconds m_timeout;
    int m_receive_buffer_bytes;
};

struct MoldUdp64SendOptions
{
    std::chrono::microseconds packet_delay{};
    std::size_t drop_packet{}; // One-based data packet number. Zero sends every packet.
    std::stop_token stop_after_session{}; // Ends the post-session re-request window early.
    MoldUdp64PacketStorage storage{ MoldUdp64PacketStorage::HEAP };
    MoldUdp64StorageProfile* storage_profile{}; // Written by the sender during send().
    std::size_t unanswered_request{}; // One-based request to leave unanswered for loss tests.
    unsigned packets_per_second{}; // Zero preserves the packet-delay mode.
    unsigned reply_packets{ 1 };
    unsigned burst_packets{ 1 }; // Send this many back-to-back at the configured average packet rate.
    std::chrono::milliseconds heartbeat_interval{ std::chrono::seconds{ 1 } };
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
