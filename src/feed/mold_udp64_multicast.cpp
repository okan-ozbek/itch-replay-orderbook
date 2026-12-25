#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <itch/feed/mold_udp64.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>

#include <itch/feed/binary_reader.h>

#include "mold_udp64_packet_ring.h"
#include "mold_udp64_wire.h"

namespace itch {

namespace {

constexpr std::size_t udp_payload_limit{ 65'507 };
constexpr std::size_t pending_packet_limit{ 4 * 1024 * 1024 };
constexpr std::chrono::milliseconds request_interval{ 100 };
constexpr std::chrono::milliseconds end_marker_interval{ 200 };
constexpr std::chrono::seconds end_of_session_grace{ 2 };
using Clock = std::chrono::steady_clock;
using detail::PacketRing;

#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
using IoSize = int;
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
bool timed_out(const int error) { return error == WSAETIMEDOUT; }
bool port_unreachable(const int error) { return error == WSAECONNRESET || error == WSAECONNREFUSED; }
#else
using NativeSocket = int;
using SocketLength = socklen_t;
using IoSize = std::size_t;
constexpr NativeSocket invalid_socket{ -1 };

int socket_error() { return errno; }
bool timed_out(const int error) { return error == EAGAIN || error == EWOULDBLOCK; }
bool port_unreachable(const int error) { return error == ECONNREFUSED; }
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
            throw_socket_error("Could not bind UDP socket");
        }
    }

    std::uint16_t port() const
    {
        sockaddr_in address{};
        SocketLength length{ sizeof(address) };
        if (getsockname(m_handle, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
            throw_socket_error("Could not read UDP port");
        }
        return ntohs(address.sin_port);
    }

    void connect_to(const sockaddr_in& peer) const
    {
        if (connect(m_handle, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer)) != 0) {
            throw_socket_error("Could not connect UDP request socket");
        }
    }

    void set_receive_timeout(const std::chrono::milliseconds timeout) const
    {
#ifdef _WIN32
        const auto value{ static_cast<DWORD>(timeout.count()) };
#else
        const timeval value{
            static_cast<decltype(timeval::tv_sec)>(timeout.count() / 1000),
            static_cast<decltype(timeval::tv_usec)>(timeout.count() % 1000 * 1000)
        };
#endif
        set_option(SOL_SOCKET, SO_RCVTIMEO, value, "Could not set UDP receive timeout");
    }

    void configure_receive_buffer(const int bytes)
    {
        if (bytes <= 0) {
            throw std::invalid_argument{ "UDP receive buffer must be positive" };
        }
        set_option(SOL_SOCKET, SO_RCVBUF, bytes, "Could not set UDP receive buffer");
        m_stats.requested_receive_bytes = bytes;
        SocketLength length{ sizeof(m_stats.granted_receive_bytes) };
        if (getsockopt(m_handle, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&m_stats.granted_receive_bytes), &length) != 0) {
            throw_socket_error("Could not read back UDP receive buffer");
        }
#ifdef SO_RXQ_OVFL
        const int enabled{ 1 };
        if (setsockopt(m_handle, SOL_SOCKET, SO_RXQ_OVFL, &enabled, sizeof(enabled)) == 0) {
            m_stats.kernel_drops = 0;
        }
#endif
    }

    [[nodiscard]] MoldUdp64SocketStats stats() const
    {
        auto result{ m_stats };
        result.datagrams = m_datagrams.load(std::memory_order_relaxed);
#ifdef SO_RXQ_OVFL
        if (result.kernel_drops) {
            result.kernel_drops = m_kernel_drops.load(std::memory_order_relaxed);
        }
#endif
        return result;
    }

    // The second socket has priority when both are readable.
    const UdpSocket* readable_until(
        const Clock::time_point deadline, const UdpSocket* recovery = nullptr, const UdpSocket* backup = nullptr,
        const bool prefer_backup = false
    ) const
    {
        while (true) {
            const auto wait{ std::chrono::ceil<std::chrono::microseconds>(std::max(deadline - Clock::now(), Clock::duration::zero())) };
            timeval interval{
                static_cast<decltype(timeval::tv_sec)>(wait.count() / 1'000'000),
                static_cast<decltype(timeval::tv_usec)>(wait.count() % 1'000'000)
            };
            fd_set readable;
            FD_ZERO(&readable);
#ifndef _WIN32
            const auto highest{ std::max({ m_handle, recovery ? recovery->m_handle : m_handle, backup ? backup->m_handle : m_handle }) };
            if (highest >= FD_SETSIZE) {
                throw std::runtime_error{ "UDP socket descriptor exceeds select capacity" };
            }
#endif
            FD_SET(m_handle, &readable);
            if (recovery) {
                FD_SET(recovery->m_handle, &readable);
            }
            if (backup) {
                FD_SET(backup->m_handle, &readable);
            }
#ifdef _WIN32
            const auto ready{ select(0, &readable, nullptr, nullptr, &interval) };
#else
            const auto ready{ select(highest + 1, &readable, nullptr, nullptr, &interval) };
            if (ready < 0 && socket_error() == EINTR) {
                continue;
            }
#endif
            if (ready < 0) {
                throw_socket_error("Could not wait for UDP datagrams");
            }
            if (ready == 0) {
                return nullptr;
            }
            if (recovery && FD_ISSET(recovery->m_handle, &readable)) {
                return recovery;
            }
            if (backup && FD_ISSET(backup->m_handle, &readable) && (prefer_backup || !FD_ISSET(m_handle, &readable))) {
                return backup;
            }
            return this;
        }
    }

    std::optional<ByteBuffer> receive(
        const std::span<std::byte> buffer, sockaddr_in* peer = nullptr, const bool tolerate_unreachable = false
    ) const
    {
        while (true) {
            SocketLength length{ sizeof(sockaddr_in) };
            const auto data{ reinterpret_cast<char*>(buffer.data()) };
            const auto capacity{ static_cast<IoSize>(buffer.size()) };
            const auto size{ read_datagram(data, capacity, peer, &length) };
            if (size >= 0) {
                m_datagrams.fetch_add(1, std::memory_order_relaxed);
                return ByteBuffer{ buffer.first(static_cast<std::size_t>(size)) };
            }

            const auto error{ socket_error() };
#ifndef _WIN32
            if (error == EINTR) {
                continue;
            }
#endif
            if (timed_out(error) || (tolerate_unreachable && port_unreachable(error))) {
                return std::nullopt;
            }
            throw std::system_error{ error, std::system_category(), "Could not receive UDP datagram" };
        }
    }

    bool send(
        const ByteBuffer packet, const sockaddr_in* destination = nullptr, const bool tolerate_unreachable = false
    ) const
    {
        const auto data{ reinterpret_cast<const char*>(packet.data()) };
        const auto length{ static_cast<IoSize>(packet.size()) };
        const auto size{ destination
            ? sendto(m_handle, data, length, 0, reinterpret_cast<const sockaddr*>(destination), sizeof(*destination))
            : ::send(m_handle, data, length, 0) };
        if (size < 0) {
            const auto error{ socket_error() };
            if (tolerate_unreachable && port_unreachable(error)) {
                return false;
            }
            throw std::system_error{ error, std::system_category(), "Could not send UDP datagram" };
        }
        if (static_cast<std::size_t>(size) != packet.size()) {
            throw std::runtime_error{ "Incomplete UDP datagram send" };
        }
        return true;
    }

private:
    std::ptrdiff_t read_datagram(char* data, const IoSize capacity, sockaddr_in* peer, SocketLength* length) const
    {
#ifdef SO_RXQ_OVFL
        if (m_stats.kernel_drops && !peer) {
            iovec payload{ data, static_cast<std::size_t>(capacity) };
            alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(std::uint32_t))> control{};
            msghdr message{};
            message.msg_iov = &payload;
            message.msg_iovlen = 1;
            message.msg_control = control.data();
            message.msg_controllen = control.size();
            const auto size{ recvmsg(m_handle, &message, 0) };
            if (size >= 0) {
                for (auto* header{ CMSG_FIRSTHDR(&message) }; header; header = CMSG_NXTHDR(&message, header)) {
                    if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SO_RXQ_OVFL &&
                        header->cmsg_len >= CMSG_LEN(sizeof(std::uint32_t))) {
                        std::uint32_t drops{};
                        std::memcpy(&drops, CMSG_DATA(header), sizeof(drops));
                        m_kernel_drops.fetch_add(static_cast<std::uint32_t>(drops - m_last_drop_sample), std::memory_order_relaxed);
                        m_last_drop_sample = drops;
                    }
                }
            }
            return size;
        }
#endif
        return peer
            ? recvfrom(m_handle, data, capacity, 0, reinterpret_cast<sockaddr*>(peer), length)
            : recv(m_handle, data, capacity, 0);
    }

#ifdef _WIN32
    Winsock m_winsock;
#endif
    NativeSocket m_handle;
    MoldUdp64SocketStats m_stats;
    mutable std::atomic<std::uint64_t> m_datagrams{};
#ifdef SO_RXQ_OVFL
    mutable std::atomic<std::uint64_t> m_kernel_drops{};
    mutable std::uint32_t m_last_drop_sample{};
#endif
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

in_addr join_multicast(UdpSocket& socket, const MulticastEndpoint& endpoint, const int buffer_bytes,
    const std::chrono::milliseconds timeout)
{
    const ip_mreq membership{ parse_multicast_group(endpoint.group), parse_ipv4(endpoint.interface_address) };
    socket.set_option(SOL_SOCKET, SO_REUSEADDR, 1, "Could not enable multicast port reuse");
#ifdef _WIN32
    socket.set_option(IPPROTO_IP, IP_MULTICAST_LOOP, DWORD{ 1 }, "Could not enable multicast loopback");
    const auto bind_address{ make_address(in_addr{}, endpoint.port) };
#else
    const auto bind_address{ make_address(membership.imr_multiaddr, endpoint.port) };
#endif
    socket.bind_to(bind_address);
    socket.configure_receive_buffer(buffer_bytes);
    socket.set_option(IPPROTO_IP, IP_ADD_MEMBERSHIP, membership, "Could not join IPv4 multicast group");
    socket.set_receive_timeout(timeout);
    return membership.imr_interface;
}

void check_sequence_range(const std::uint64_t sequence, const std::uint16_t count)
{
    if (sequence > std::numeric_limits<std::uint64_t>::max() - count) {
        throw std::runtime_error{ "MoldUDP64 message sequence overflow" };
    }
}

struct MessageBlocks
{
    std::uint16_t count;
    bool recovered;
    std::size_t slot;
    std::vector<std::byte> heap;
    ByteBuffer bytes;
    Clock::time_point received_at{};

    MessageBlocks(
        const std::uint16_t count, const ByteBuffer blocks, PacketRing& ring,
        const bool recovered = false, const Clock::time_point received = {}
    )
        : count{ count }, recovered{ recovered }, slot{ ring.acquire(blocks.size()) }, received_at{ received }
    {
        if (slot == PacketRing::no_slot) {
            heap.assign(blocks.begin(), blocks.end());
            bytes = heap;
        } else {
            bytes = ring.store(slot, blocks);
        }
    }

    MessageBlocks(const MessageBlocks&) = delete;
    MessageBlocks& operator=(const MessageBlocks&) = delete;

    [[nodiscard]] std::size_t heap_allocations() const { return 1 + !heap.empty(); }
};

class ReceiveSequence
{
public:
    ReceiveSequence(const std::function<void(ByteBuffer, Clock::time_point)>& visit, const MoldUdp64RecoveryOptions options)
        : m_visit{ visit }, m_profile{ options.profile }, m_request_window{ options.request_window }
        , m_multi_reply{ options.multi_reply }
        , m_storage{ options.storage == MoldUdp64PacketStorage::RING ? pending_packet_limit : 0 }
    {}

    [[nodiscard]] std::uint64_t next() const { return m_next; }
    [[nodiscard]] std::uint64_t observed_through() const { return m_high_water; }
    [[nodiscard]] bool has_gap() const { return m_next < m_high_water; }
    [[nodiscard]] bool finished() const { return m_end == m_next; }
    [[nodiscard]] MoldUdp64RecoveryStats stats() const { return m_stats; }
    [[nodiscard]] bool reset_serial_retry() const { return !m_multi_reply || m_next >= m_serial_end; }

    Clock::time_point request(
        const UdpSocket& socket, const MoldUdp64Session& session, const Clock::time_point now,
        const Clock::time_point serial_retry
    )
    {
        if (m_request_window == 1) {
            if (now < serial_retry) {
                return serial_retry;
            }
            request_serial(socket, session);
            return now + request_interval;
        }

        const auto started{ m_profile ? Clock::now() : Clock::time_point{} };
        auto requests{ std::span{ m_in_flight }.first(m_request_window) };
        for (auto& range : requests) {
            if (range.active() && range.first < m_next) {
                range.advance(m_next, m_multi_reply);
            }
        }

        auto cursor{ m_next };
        auto pending{ m_pending.begin() };
        for (auto& free : requests) {
            if (free.active()) {
                continue;
            }
            while (cursor < m_high_water) {
                while (pending != m_pending.end() && pending->first <= cursor) {
                    cursor = std::max(cursor, pending->first + pending->second.count);
                    ++pending;
                }
                auto limit{ pending == m_pending.end() ? m_high_water : pending->first };
                const auto before{ cursor };
                for (const auto& range : requests) {
                    if (range.active() && range.first <= cursor && cursor < range.end) {
                        cursor = range.end;
                    } else if (range.active() && range.first > cursor) {
                        limit = std::min(limit, range.first);
                    }
                }
                if (before == cursor && cursor < limit) {
                    // A reply may fit fewer messages, in which case the slot re-requests the remainder.
                    const std::uint64_t messages_per_request{ m_multi_reply ? 392u : 98u };
                    free = { cursor, cursor + std::min(limit - cursor, messages_per_request) };
                    cursor = free.end;
                    break;
                }
            }
        }

        auto next_retry{ Clock::time_point::max() };
        for (auto& range : requests) {
            if (!range.active()) {
                continue;
            }
            if (now >= range.retry_at) {
                const auto count{ static_cast<std::uint16_t>(range.end - range.first) };
                if (socket.send(encode_mold_udp64_request({ session, range.first, count }), nullptr, true)) {
                    ++m_stats.requests_sent;
                    if (m_profile) {
                        m_profile->retries_sent += range.sent_at.has_value();
                        range.sent_at = Clock::now();
                    }
                }
                range.retry_at = now + request_interval;
            }
            next_retry = std::min(next_retry, range.retry_at);
        }
        if (m_profile) {
            m_profile->request_work += Clock::now() - started;
            const auto sent{ std::ranges::count_if(requests, [](const auto& range) { return range.active() && range.sent_at; }) };
            m_profile->peak_requests_in_flight = std::max(m_profile->peak_requests_in_flight, static_cast<std::size_t>(sent));
        }
        return next_retry;
    }

    void request_serial(const UdpSocket& socket, const MoldUdp64Session& session)
    {
        const auto started{ m_profile ? Clock::now() : Clock::time_point{} };
        const auto limit{ m_pending.empty() ? m_high_water : m_pending.begin()->first };
        const auto count{ std::min<std::uint64_t>(limit - m_next, std::numeric_limits<std::uint16_t>::max()) };
        m_serial_end = m_next + count;
        const auto sent{ socket.send(encode_mold_udp64_request({ session, m_next, static_cast<std::uint16_t>(count) }), nullptr, true) };
        if (sent) {
            ++m_stats.requests_sent;
        }
        if (m_profile) {
            const auto finished{ Clock::now() };
            m_profile->request_work += finished - started;
            if (sent) {
                m_profile->retries_sent += m_profile_request && m_profile_request->first == m_next;
                m_profile_request = { m_next, finished };
                m_profile->peak_requests_in_flight = 1;
            }
        }
    }

    void observe_reply(const std::uint64_t sequence, const Clock::time_point received)
    {
        if (m_profile_request && m_profile_request->first == sequence) {
            m_profile->reply_turnaround += received - m_profile_request->second;
            ++m_profile->matched_replies;
            m_profile_request.reset();
        }
        for (auto& range : std::span{ m_in_flight }.first(m_request_window)) {
            if (range.active() && range.first == sequence && range.sent_at) {
                m_profile->reply_turnaround += received - *range.sent_at;
                ++m_profile->matched_replies;
                range.sent_at.reset();
                break;
            }
        }
    }

    void ingest(const MoldUdp64Packet& packet, const bool recovered, const Clock::time_point received_at)
    {
        const bool end_marker{ packet.count == mold_udp64_end_of_session };
        const std::uint16_t count{ end_marker ? std::uint16_t{} : packet.count };
        check_sequence_range(packet.sequence, count);
        const auto end{ packet.sequence + count };

        if (end_marker && end < m_next) {
            return;
        }
        if (packet.sequence > m_next) {
            if (!has_gap()) {
                m_gap_started = Clock::now();
            }
        }
        if ((m_end && end > *m_end) || (end_marker && end < m_high_water)) {
            throw std::runtime_error{ "Inconsistent MoldUDP64 End of Session sequence" };
        }
        m_high_water = std::max(m_high_water, end);

        if (end_marker) {
            m_end = end;
        }
        if (count == 0 || end <= m_next) {
            return;
        }
        if (packet.sequence > m_next) {
            if (packet.message_blocks.size() <= pending_packet_limit - m_pending_bytes) {
                const auto started{ m_profile ? Clock::now() : Clock::time_point{} };
                const auto [entry, inserted]{
                    m_pending.try_emplace(packet.sequence, count, packet.message_blocks, m_storage, recovered, received_at)
                };
                if (inserted) {
                    m_pending_bytes += entry->second.bytes.size();
                    if (m_profile) {
                        auto& storage{ m_profile->pending_packets };
                        storage.store_time += Clock::now() - started;
                        ++storage.packets_stored;
                        storage.heap_allocations += entry->second.heap_allocations();
                        storage.bytes_copied += entry->second.bytes.size();
                    }
                }
                acknowledge(packet.sequence, packet.sequence + entry->second.count);
            }
            return;
        }

        apply(packet.sequence, end, packet.message_blocks, recovered, received_at);
        while (!m_pending.empty() && m_pending.begin()->first <= m_next) {
            const auto& [sequence, blocks]{ *m_pending.begin() };
            apply(sequence, sequence + blocks.count, blocks.bytes, blocks.recovered, blocks.received_at);
            m_pending_bytes -= blocks.bytes.size();
            m_storage.release(blocks.slot);
            m_pending.erase(m_pending.begin());
        }
        if (m_gap_started && !has_gap()) {
            m_stats.last_recovery_latency = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - *m_gap_started);
            m_gap_started.reset();
        }
    }

private:
    struct InFlight
    {
        std::uint64_t first{};
        std::uint64_t end{};
        Clock::time_point retry_at{ Clock::time_point::min() };
        std::optional<Clock::time_point> sent_at{};

        [[nodiscard]] bool active() const { return first < end; }

        void advance(const std::uint64_t received_end, const bool multi_reply)
        {
            first = std::min(received_end, end);
            if (!multi_reply || !active()) {
                retry_at = Clock::time_point::min();
                sent_at.reset();
            }
        }
    };

    void acknowledge(const std::uint64_t first, const std::uint64_t end)
    {
        for (auto& range : std::span{ m_in_flight }.first(m_request_window)) {
            if (range.active() && first <= range.first && range.first < end) {
                range.advance(end, m_multi_reply);
            }
        }
    }

    void apply(
        const std::uint64_t first, const std::uint64_t end, const ByteBuffer blocks,
        const bool recovered, const Clock::time_point received_at
    )
    {
        if (end <= m_next) {
            return;
        }
        const bool profile{ m_profile && m_gap_started };
        const auto started{ profile ? Clock::now() : Clock::time_point{} };
        std::size_t offset{};
        for (auto sequence{ first }; sequence < end; ++sequence) {
            const auto payload{ read_frame(blocks, offset) };
            if (sequence >= m_next) {
                m_visit(payload, received_at);
            }
        }
        if (recovered) {
            m_stats.messages_recovered += static_cast<std::size_t>(end - std::max(first, m_next));
        }
        m_next = end;
        if (profile) {
            m_profile->book_catch_up += Clock::now() - started;
        }
    }

    const std::function<void(ByteBuffer, Clock::time_point)>& m_visit;
    MoldUdp64RecoveryProfile* m_profile;
    std::size_t m_request_window;
    bool m_multi_reply;
    std::uint64_t m_serial_end{};
    std::array<InFlight, MoldUdp64RecoveryOptions::max_request_window> m_in_flight;
    std::optional<std::pair<std::uint64_t, Clock::time_point>> m_profile_request;
    std::uint64_t m_next{ 1 };
    std::uint64_t m_high_water{ 1 };
    std::optional<std::uint64_t> m_end;
    PacketRing m_storage;
    std::map<std::uint64_t, MessageBlocks> m_pending;
    std::size_t m_pending_bytes{};
    std::optional<Clock::time_point> m_gap_started;
    MoldUdp64RecoveryStats m_stats;
};

class ReplayCache
{
public:
    ReplayCache(const MoldUdp64PacketStorage storage, MoldUdp64StorageProfile* profile)
        : m_profile{ profile }, m_storage{ storage == MoldUdp64PacketStorage::RING ? MoldUdp64Sender::replay_cache_capacity : 0 }
    {}

    void remember(const std::uint64_t sequence, const std::uint16_t count, const ByteBuffer blocks)
    {
        const auto started{ m_profile ? Clock::now() : Clock::time_point{} };
        const auto allocations{ m_packets.try_emplace(sequence, count, blocks, m_storage).first->second.heap_allocations() };
        m_bytes += blocks.size();
        while (m_bytes > MoldUdp64Sender::replay_cache_capacity) {
            m_bytes -= m_packets.begin()->second.bytes.size();
            m_storage.release(m_packets.begin()->second.slot);
            m_packets.erase(m_packets.begin());
        }
        if (m_profile) {
            m_profile->store_time += Clock::now() - started;
            ++m_profile->packets_stored;
            m_profile->heap_allocations += allocations;
            m_profile->bytes_copied += blocks.size();
        }
    }

    void reply(MoldUdp64Request request, const UdpSocket& socket, const sockaddr_in& peer, const unsigned packets) const
    {
        for (unsigned index{}; index < packets && request.count != 0; ++index) {
            const auto sent{ reply_once(request, socket, peer) };
            if (sent == 0) {
                return;
            }
            request.sequence += sent;
            request.count = static_cast<std::uint16_t>(request.count - sent);
        }
    }

private:
    std::uint16_t reply_once(const MoldUdp64Request& request, const UdpSocket& socket, const sockaddr_in& peer) const
    {
        auto entry{ m_packets.upper_bound(request.sequence) };
        if (entry == m_packets.begin()) {
            return 0;
        }
        --entry;
        const auto first_offset{ request.sequence - entry->first };
        if (first_offset >= entry->second.count) {
            return 0;
        }

        std::array<std::byte, MoldUdp64Sender::packet_size_limit> response;
        std::size_t used{ mold_udp64_header_size };
        std::uint16_t count{};
        std::size_t skip{ static_cast<std::size_t>(first_offset) };
        for (; entry != m_packets.end() && count < request.count; ++entry) {
            const ByteBuffer blocks{ entry->second.bytes };
            std::size_t offset{};
            for (; skip > 0; --skip) {
                read_frame(blocks, offset);
            }
            while (offset < blocks.size() && count < request.count) {
                const auto start{ offset };
                read_frame(blocks, offset);
                const auto block_size{ offset - start };
                if (block_size > response.size() - used) {
                    offset = start;
                    break;
                }
                std::ranges::copy(blocks.subspan(start, block_size), response.begin() + used);
                used += block_size;
                ++count;
            }
            if (offset < blocks.size() || count == request.count || used + detail::length_prefix_size > response.size()) {
                break;
            }
        }
        detail::write_mold_udp64_header(std::span{ response }.first<mold_udp64_header_size>(), request.session, request.sequence, count);
        return socket.send(ByteBuffer{ response }.first(used), &peer, true) ? count : 0;
    }

    MoldUdp64StorageProfile* m_profile;
    PacketRing m_storage;
    std::map<std::uint64_t, MessageBlocks> m_packets;
    std::size_t m_bytes{};
};

} // namespace

class MoldUdp64Receiver::Socket : public UdpSocket
{
public:
    in_addr interface_address{};
    std::optional<UdpSocket> backup;
    std::optional<UdpSocket> requests;
    MoldUdp64RecoveryOptions options{};
};

MoldUdp64Receiver::MoldUdp64Receiver(
    const MulticastEndpoint& endpoint, const std::chrono::milliseconds timeout, const int receive_buffer_bytes
)
    : m_socket{ std::make_unique<Socket>() }
    , m_timeout{ timeout }
    , m_receive_buffer_bytes{ receive_buffer_bytes }
{
    if (timeout.count() <= 0 || timeout.count() > std::numeric_limits<int>::max()) {
        throw std::invalid_argument{ "MoldUDP64 receive timeout is out of range" };
    }

    m_socket->interface_address = join_multicast(*m_socket, endpoint, m_receive_buffer_bytes, timeout);
}

MoldUdp64Receiver::~MoldUdp64Receiver() = default;

std::uint16_t MoldUdp64Receiver::port() const
{
    return m_socket->port();
}

MoldUdp64SocketStats MoldUdp64Receiver::multicast_stats() const
{
    return m_socket->stats();
}

std::optional<MoldUdp64SocketStats> MoldUdp64Receiver::backup_stats() const
{
    return m_socket->backup ? std::optional{ m_socket->backup->stats() } : std::nullopt;
}

std::uint16_t MoldUdp64Receiver::add_backup_feed(const MulticastEndpoint& endpoint)
{
    if (m_socket->backup) {
        throw std::logic_error{ "A backup multicast feed is already configured" };
    }
    try {
        join_multicast(m_socket->backup.emplace(), endpoint, m_receive_buffer_bytes, m_timeout);
    } catch (...) {
        m_socket->backup.reset();
        throw;
    }
    return m_socket->backup->port();
}

std::optional<MoldUdp64SocketStats> MoldUdp64Receiver::recovery_socket_stats() const
{
    return m_socket->requests ? std::optional{ m_socket->requests->stats() } : std::nullopt;
}

MoldUdp64GapError::MoldUdp64GapError(const std::uint64_t expected, const std::uint64_t through)
    : std::runtime_error{ std::format(
          "Unrecoverable MoldUDP64 sequence gap: expected {}, observed through {} (exclusive); book is stale",
          expected, through
      ) }
    , next_expected{ expected }
    , observed_through{ through }
{}

void MoldUdp64Receiver::recover_from(const MoldUdp64RequestServer& server, const MoldUdp64RecoveryOptions options)
{
    if (options.request_window == 0 || options.request_window > MoldUdp64RecoveryOptions::max_request_window) {
        throw std::invalid_argument{ "MoldUDP64 recovery request window must be between 1 and 4" };
    }
    const auto address{ parse_ipv4(server.address) };
    const auto host{ ntohl(address.s_addr) };
    if (host == 0 || host >= 0xe0000000 || server.port == 0) {
        throw std::invalid_argument{ "MoldUDP64 request server requires a unicast IPv4 address and a nonzero port" };
    }

    auto& requests{ m_socket->requests.emplace() };
    try {
        requests.bind_to(make_address(m_socket->interface_address, 0));
        requests.configure_receive_buffer(m_receive_buffer_bytes);
        requests.connect_to(make_address(address, server.port));
        m_socket->options = options;
    }
    catch (...) {
        m_socket->requests.reset();
        throw;
    }
}

MoldUdp64RecoveryStats MoldUdp64Receiver::receive(
    const std::function<void(ByteBuffer)>& visit,
    std::optional<MoldUdp64Session> expected_session,
    const std::function<void(MoldUdp64BookStatus)>& observe_status
)
{
    return receive_timed([&](const ByteBuffer bytes, Clock::time_point) { visit(bytes); }, expected_session, observe_status);
}

MoldUdp64RecoveryStats MoldUdp64Receiver::receive_timed(
    const std::function<void(ByteBuffer, Clock::time_point)>& visit,
    std::optional<MoldUdp64Session> expected_session,
    const std::function<void(MoldUdp64BookStatus)>& observe_status
)
{
    std::array<std::byte, udp_payload_limit> buffer;
    const auto* requests{ m_socket->requests ? &*m_socket->requests : nullptr };
    const auto* backup{ m_socket->backup ? &*m_socket->backup : nullptr };
    bool prefer_backup{};
    const auto options{ requests ? m_socket->options : MoldUdp64RecoveryOptions{} };
    auto* profile{ options.profile };
    if (profile) {
        *profile = {};
    }
    ReceiveSequence sequence{ visit, options };
    auto deadline{ Clock::now() + m_timeout };
    auto retry_at{ Clock::time_point::min() };
    const auto notify = [&](const MoldUdp64BookState state, const Clock::time_point arrived = Clock::now()) {
        if (observe_status) {
            observe_status({ state, sequence.next(), sequence.observed_through(), arrived });
        }
    };
    const auto fail_gap = [&] {
        notify(MoldUdp64BookState::UNRECOVERABLE);
        throw MoldUdp64GapError{ sequence.next(), sequence.observed_through() };
    };

    while (!sequence.finished()) {
        const auto now{ Clock::now() };
        const bool recovering{ sequence.has_gap() };
        if (now >= deadline) {
            if (recovering) {
                fail_gap();
            }
            notify(MoldUdp64BookState::UNRECOVERABLE);
            throw std::runtime_error{ "Timed out waiting for a MoldUDP64 packet" };
        }
        if (recovering && requests) {
            retry_at = sequence.request(*requests, *expected_session, now, retry_at);
        }
        const bool profile_wait{ profile && recovering };
        const auto wait_started{ profile_wait ? Clock::now() : Clock::time_point{} };
        const auto* ready{ requests || backup
            ? m_socket->readable_until(recovering && requests ? std::min(deadline, retry_at) : deadline,
                requests, backup, prefer_backup)
            : m_socket.get() };
        if (!ready) {
            if (profile_wait) {
                profile->socket_wait += Clock::now() - wait_started;
            }
            continue;
        }
        if (backup && ready != requests) {
            prefer_backup = ready != backup;
        }
        const bool recovered{ ready == requests };
        const auto datagram{ ready->receive(buffer, nullptr, recovered) };
        const auto received{ Clock::now() };
        if (profile_wait) {
            profile->socket_wait += received - wait_started;
        }
        if (!datagram) {
            if (!requests && !backup) {
                notify(MoldUdp64BookState::UNRECOVERABLE);
                throw std::runtime_error{ "Timed out waiting for a MoldUDP64 packet" };
            }
            continue;
        }
        const auto packet{ decode_mold_udp64_packet(*datagram) };
        if (packet.sequence == 0) {
            throw std::runtime_error{ "Invalid zero MoldUDP64 sequence" };
        }
        if (!expected_session) {
            expected_session = packet.session;
        }
        if (*expected_session != packet.session) {
            throw std::runtime_error{ "Unexpected MoldUDP64 session" };
        }
        if (profile_wait && recovered) {
            sequence.observe_reply(packet.sequence, received);
        }
        const auto before{ sequence.next() };
        sequence.ingest(packet, recovered, received);
        if (!recovering && sequence.has_gap()) {
            notify(MoldUdp64BookState::STALE, received);
            if (!requests && !backup) {
                fail_gap();
            }
        } else if (recovering && !sequence.has_gap()) {
            notify(MoldUdp64BookState::RECOVERED, received);
        }
        if (!recovering || sequence.next() != before) {
            deadline = Clock::now() + m_timeout;
            if (!recovering || sequence.reset_serial_retry()) {
                retry_at = Clock::time_point::min();
            }
        }
    }
    return sequence.stats();
}

class MoldUdp64Sender::Sockets
{
public:
    UdpSocket multicast;
    sockaddr_in destination{};
    std::optional<UdpSocket> requests;
};

MoldUdp64Sender::MoldUdp64Sender(const MulticastEndpoint& endpoint, const std::optional<std::uint16_t> request_port)
    : m_sockets{ std::make_unique<Sockets>() }
{
    if (endpoint.port == 0) {
        throw std::invalid_argument{ "MoldUDP64 sender requires a nonzero multicast port" };
    }
    const auto interface_address{ parse_ipv4(endpoint.interface_address) };
    m_sockets->destination = make_address(parse_multicast_group(endpoint.group), endpoint.port);
    auto& socket{ m_sockets->multicast };
    socket.set_option(IPPROTO_IP, IP_MULTICAST_IF, interface_address, "Could not set multicast interface");
#ifdef _WIN32
    socket.set_option(IPPROTO_IP, IP_MULTICAST_TTL, DWORD{ 1 }, "Could not set multicast TTL");
#else
    socket.set_option(IPPROTO_IP, IP_MULTICAST_TTL, static_cast<unsigned char>(1), "Could not set multicast TTL");
    socket.set_option(IPPROTO_IP, IP_MULTICAST_LOOP, static_cast<unsigned char>(1), "Could not enable multicast loopback");
#endif
    if (request_port) {
        m_sockets->requests.emplace().bind_to(make_address(interface_address, *request_port));
    }
}

MoldUdp64Sender::~MoldUdp64Sender() = default;

std::optional<std::uint16_t> MoldUdp64Sender::request_port() const
{
    return m_sockets->requests ? std::optional{ m_sockets->requests->port() } : std::nullopt;
}

void MoldUdp64Sender::send(
    std::istream& input, const MoldUdp64Session& session, const MoldUdp64SendOptions options
)
{
    if (options.packet_delay.count() < 0 || (options.packet_delay.count() != 0 && options.packets_per_second != 0)) {
        throw std::invalid_argument{ "MoldUDP64 sender accepts either a nonnegative packet delay or a packet rate" };
    }
    if (options.reply_packets == 0 || options.reply_packets > 16) {
        throw std::invalid_argument{ "MoldUDP64 reply packet limit must be from 1 to 16" };
    }
    if (options.burst_packets == 0 || options.heartbeat_interval.count() < 0) {
        throw std::invalid_argument{ "MoldUDP64 sender requires a positive burst size and a nonnegative heartbeat interval" };
    }
    const auto spacing{ options.packets_per_second == 0 ? std::chrono::nanoseconds{}
        : std::chrono::nanoseconds{ (1'000'000'000LL + options.packets_per_second - 1) / options.packets_per_second } };
    auto next_send{ Clock::now() };

    if (options.storage_profile) {
        *options.storage_profile = {};
    }
    const auto* requests{ m_sockets->requests ? &*m_sockets->requests : nullptr };
    ReplayCache cache{ requests ? options.storage : MoldUdp64PacketStorage::HEAP, options.storage_profile };
    std::array<std::byte, udp_payload_limit> request_buffer;
    std::size_t requests_received{};
    const auto serve_request = [&] {
        sockaddr_in peer{};
        const auto datagram{ requests->receive(request_buffer, &peer, true) };
        const auto request{ datagram ? decode_mold_udp64_request(*datagram) : std::nullopt };
        if (request && request->session == session && ++requests_received != options.unanswered_request) {
            cache.reply(*request, *requests, peer, options.reply_packets);
        }
    };
    const auto serve_until = [&](const Clock::time_point deadline, const std::stop_token& stop = {}) {
        while (!stop.stop_requested()) {
            const auto now{ Clock::now() };
            if (now >= deadline) {
                return;
            }
            // Readability still wakes the socket immediately when a request arrives.
            const auto wake{ stop.stop_possible()
                ? std::min(deadline, now + std::chrono::milliseconds{ 10 })
                : deadline };
            if (requests->readable_until(wake)) {
                serve_request();
            }
        }
    };

    std::array<std::byte, packet_size_limit> buffer;
    std::uint64_t sequence{ 1 };
    std::uint16_t count{};
    std::size_t used{ mold_udp64_header_size };
    std::size_t data_packets{};
    std::atomic<std::uint64_t> heartbeat_sequence{ 1 };

    const auto send_packet = [&](const std::uint16_t message_count) {
        detail::write_mold_udp64_header(std::span{ buffer }.first<mold_udp64_header_size>(), session, sequence, message_count);
        m_sockets->multicast.send(ByteBuffer{ buffer }.first(used), &m_sockets->destination);
    };

    const auto flush = [&] {
        if (count == 0) {
            return;
        }
        if (spacing.count() != 0 && data_packets % options.burst_packets == 0) {
            if (requests) {
                serve_until(next_send);
            } else {
                std::this_thread::sleep_until(next_send);
            }
            next_send = Clock::now() + spacing * options.burst_packets;
        }
        check_sequence_range(sequence, count);
        if (requests) {
            cache.remember(sequence, count, ByteBuffer{ buffer }.subspan(mold_udp64_header_size, used - mold_udp64_header_size));
        }
        if (++data_packets != options.drop_packet) {
            send_packet(count);
        }
        sequence += count;
        heartbeat_sequence.store(sequence, std::memory_order_release);
        count = 0;
        used = mold_udp64_header_size;
        if (requests) {
            if (options.packet_delay.count() > 0) {
                serve_until(Clock::now() + options.packet_delay);
            } else if (requests->readable_until(Clock::now())) {
                serve_request();
            }
        } else if (options.packet_delay.count() > 0) {
            std::this_thread::sleep_for(options.packet_delay);
        }
    };

    send_packet(0);
    std::exception_ptr heartbeat_failure;
    std::jthread heartbeat;
    if (options.heartbeat_interval.count() > 0) {
        heartbeat = std::jthread{ [&](const std::stop_token stop) {
            std::mutex mutex;
            std::unique_lock lock{ mutex };
            std::condition_variable_any wait;
            try {
                while (!stop.stop_requested()) {
                    wait.wait_for(lock, stop, options.heartbeat_interval, [] { return false; });
                    if (!stop.stop_requested()) {
                        std::array<std::byte, mold_udp64_header_size> control;
                        detail::write_mold_udp64_header(control, session, heartbeat_sequence.load(std::memory_order_acquire), 0);
                        m_sockets->multicast.send(control, &m_sockets->destination);
                    }
                }
            } catch (...) {
                heartbeat_failure = std::current_exception();
            }
        } };
    }
    detail::for_each_block_frame(input, [&](const ByteBuffer payload) {
        const auto block_size{ detail::length_prefix_size + payload.size() };
        if (block_size > buffer.size() - mold_udp64_header_size) {
            throw std::runtime_error{ "ITCH message exceeds the MoldUDP64 sender packet size" };
        }
        if (block_size > buffer.size() - used) {
            flush();
        }
        detail::write_big_endian(payload.size(), std::span{ buffer }.subspan(used, detail::length_prefix_size));
        std::ranges::copy(payload, buffer.begin() + used + detail::length_prefix_size);
        used += block_size;
        ++count;
    });
    flush();
    if (heartbeat.joinable()) {
        heartbeat.request_stop();
        heartbeat.join();
    }
    if (heartbeat_failure) {
        std::rethrow_exception(heartbeat_failure);
    }
    if (options.drop_packet > data_packets) {
        throw std::runtime_error{ "Requested data packet to drop is beyond the end of the capture" };
    }
    send_packet(mold_udp64_end_of_session);
    if (requests) {
        // A loss at the tail may only become visible when the receiver sees End of Session.
        const auto deadline{ Clock::now() + end_of_session_grace };
        const auto serving = [&] { return !options.stop_after_session.stop_requested() && Clock::now() < deadline; };
        while (serving()) {
            serve_until(std::min(deadline, Clock::now() + end_marker_interval), options.stop_after_session);
            if (serving()) {
                send_packet(mold_udp64_end_of_session);
            }
        }
    }
}

void send_mold_udp64(
    std::istream& input, const MulticastEndpoint& endpoint, const MoldUdp64Session& session,
    const std::chrono::microseconds packet_delay
)
{
    MoldUdp64Sender{ endpoint }.send(input, session, { packet_delay });
}

} // namespace itch
