#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <ws2bth.h>
#include <initguid.h>
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>
#pragma comment(lib, "ws2_32")

// Byte-stream links Save Sync runs over. Every transport gives the same Link, so pairing,
// encryption and the sync protocol are identical on Wi-Fi/LAN and Bluetooth.
namespace PS::SaveSync {
inline constexpr unsigned short TcpPort = 47830;       // Sync stream. (AFK uses 47811/47812, GE 27052.)
inline constexpr unsigned short DiscoveryPort = 47831; // UDP broadcast "HSS1?" -> hello JSON.
// Bluetooth RFCOMM service class for Helpy Save Sync.
// {b7d1c0de-5a7e-4c1a-9e55-48656c707953}
DEFINE_GUID(SaveSyncBluetoothService, 0xb7d1c0de, 0x5a7e, 0x4c1a, 0x9e, 0x55, 0x48, 0x65, 0x6c, 0x70, 0x79, 0x53);
inline constexpr uint32_t MaxFrame = 8u << 20;

class Link {
public:
    virtual ~Link() = default;
    virtual void Write(std::string_view bytes) = 0;
    virtual void ReadExact(char* out, size_t n) = 0; // Throws on close or timeout.
    virtual void Close() = 0;
    virtual std::string Describe() const = 0;        // "lan 192.168.1.20", "bluetooth", "loopback".
};
inline void WriteFrame(Link& link, std::string_view payload) {
    if (payload.size() > MaxFrame) throw std::runtime_error("Save sync frame too large");
    const auto n = static_cast<uint32_t>(payload.size());
    const char header[4]{char(n >> 24), char(n >> 16), char(n >> 8), char(n)};
    link.Write(std::string(header, 4) + std::string(payload));
}
inline std::string ReadFrame(Link& link) {
    unsigned char header[4]; link.ReadExact(reinterpret_cast<char*>(header), 4);
    const uint32_t n = uint32_t(header[0]) << 24 | uint32_t(header[1]) << 16 | uint32_t(header[2]) << 8 | header[3];
    if (n > MaxFrame) throw std::runtime_error("Save sync frame too large");
    std::string payload(n, '\0'); if (n) link.ReadExact(payload.data(), n);
    return payload;
}

// In-process pair of links, for tests and for apps inside Helpy's own process.
class Loopback final : public Link {
    struct Pipe { std::mutex Mutex; std::condition_variable Ready; std::deque<char> Bytes; bool Closed = false; };
public:
    static std::pair<std::shared_ptr<Link>, std::shared_ptr<Link>> Pair() {
        auto a = std::make_shared<Pipe>(), b = std::make_shared<Pipe>();
        return {std::shared_ptr<Link>(new Loopback(a, b)), std::shared_ptr<Link>(new Loopback(b, a))};
    }
    void Write(std::string_view bytes) override {
        std::lock_guard lock(m_out->Mutex); if (m_out->Closed) throw std::runtime_error("Save sync link closed");
        m_out->Bytes.insert(m_out->Bytes.end(), bytes.begin(), bytes.end()); m_out->Ready.notify_all();
    }
    void ReadExact(char* out, size_t n) override {
        std::unique_lock lock(m_in->Mutex);
        for (size_t i = 0; i < n; ++i) {
            if (!m_in->Ready.wait_for(lock, std::chrono::seconds(30), [&] { return !m_in->Bytes.empty() || m_in->Closed; }) || m_in->Bytes.empty())
                throw std::runtime_error("Save sync link closed");
            out[i] = m_in->Bytes.front(); m_in->Bytes.pop_front();
        }
    }
    void Close() override { for (auto* p : {m_in.get(), m_out.get()}) { std::lock_guard lock(p->Mutex); p->Closed = true; p->Ready.notify_all(); } }
    std::string Describe() const override { return "loopback"; }
private:
    Loopback(std::shared_ptr<Pipe> in, std::shared_ptr<Pipe> out) : m_in(std::move(in)), m_out(std::move(out)) {}
    std::shared_ptr<Pipe> m_in, m_out;
};

// Winsock, shared by TCP and Bluetooth RFCOMM (both are stream sockets).
struct Winsock { Winsock() { WSADATA d{}; if (WSAStartup(MAKEWORD(2, 2), &d)) throw std::runtime_error("Networking is unavailable"); } ~Winsock() { WSACleanup(); } };
class SocketLink final : public Link {
public:
    SocketLink(SOCKET s, std::string where, int timeoutMs = 30000) : m_socket(s), m_where(std::move(where)) {
        setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
        setsockopt(m_socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    }
    ~SocketLink() override { Close(); }
    void Write(std::string_view bytes) override {
        while (!bytes.empty()) {
            const int sent = send(m_socket, bytes.data(), static_cast<int>(std::min<size_t>(bytes.size(), 1 << 20)), 0);
            if (sent <= 0) throw std::runtime_error("Save sync connection lost");
            bytes.remove_prefix(static_cast<size_t>(sent));
        }
    }
    void ReadExact(char* out, size_t n) override {
        while (n) {
            const int got = recv(m_socket, out, static_cast<int>(std::min<size_t>(n, 1 << 20)), 0);
            if (got <= 0) throw std::runtime_error("Save sync connection lost or timed out");
            out += got; n -= static_cast<size_t>(got);
        }
    }
    void Close() override { if (m_socket != INVALID_SOCKET) { shutdown(m_socket, SD_BOTH); closesocket(m_socket); m_socket = INVALID_SOCKET; } }
    std::string Describe() const override { return m_where; }
private:
    SOCKET m_socket;
    std::string m_where;
};

// ---- Wi-Fi / LAN (TCP) ----
inline std::string Address(const sockaddr* a) {
    char text[INET6_ADDRSTRLEN]{};
    if (a->sa_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(a)->sin_addr, text, sizeof(text));
    else if (a->sa_family == AF_INET6) inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr, text, sizeof(text));
    return text;
}
// Only private-network peers: loopback, RFC 1918, link-local and IPv6 ULA. Save Sync never crosses the internet.
inline bool LocalPeer(const sockaddr* a) {
    if (a->sa_family == AF_INET) {
        const auto ip = ntohl(reinterpret_cast<const sockaddr_in*>(a)->sin_addr.s_addr);
        return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
    }
    if (a->sa_family == AF_INET6) {
        const auto& b = reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr.u.Byte;
        static const unsigned char loop[16]{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
        return std::memcmp(b, loop, 16) == 0 || (b[0] & 0xfe) == 0xfc || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80);
    }
    return false;
}
inline std::shared_ptr<Link> ConnectTcp(const std::string& host, unsigned short port = TcpPort) {
    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC; addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found) || !found) throw std::runtime_error("Cannot find that device on the network");
    std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> list(found, freeaddrinfo);
    for (auto* a = found; a; a = a->ai_next) {
        if (!LocalPeer(a->ai_addr)) continue;
        const SOCKET s = socket(a->ai_family, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) continue;
        if (connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) return std::make_shared<SocketLink>(s, "lan " + Address(a->ai_addr));
        closesocket(s);
    }
    throw std::runtime_error("Could not connect. Check both devices are on the same Wi-Fi and Helpy Save Sync is on.");
}
class TcpListener {
public:
    // loopbackOnly: accept only from this PC (tests; avoids a firewall prompt).
    explicit TcpListener(unsigned short port = TcpPort, bool loopbackOnly = false) {
        m_socket = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
        if (m_socket != INVALID_SOCKET) {
            DWORD dual = 0; setsockopt(m_socket, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&dual), sizeof(dual));
            BOOL exclusive = TRUE; setsockopt(m_socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
            sockaddr_in6 at{}; at.sin6_family = AF_INET6; at.sin6_port = htons(port); at.sin6_addr = loopbackOnly ? in6addr_loopback : in6addr_any;
            if (bind(m_socket, reinterpret_cast<sockaddr*>(&at), sizeof(at)) == 0 && listen(m_socket, 4) == 0) {
                int len = sizeof(at); getsockname(m_socket, reinterpret_cast<sockaddr*>(&at), &len); m_port = ntohs(at.sin6_port);
                return;
            }
            closesocket(m_socket); m_socket = INVALID_SOCKET;
        }
        // Fallback to IPv4 when IPv6 is disabled (e.g. Linux/Proton hosts with ipv6.disable=1).
        m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (m_socket == INVALID_SOCKET) throw std::runtime_error("Cannot open the sync port");
        BOOL exclusive = TRUE; setsockopt(m_socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
        sockaddr_in at4{}; at4.sin_family = AF_INET; at4.sin_port = htons(port); at4.sin_addr.s_addr = htonl(loopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
        if (bind(m_socket, reinterpret_cast<sockaddr*>(&at4), sizeof(at4)) || listen(m_socket, 4)) { closesocket(m_socket); m_socket = INVALID_SOCKET; throw std::runtime_error("The sync port is in use"); }
        int len = sizeof(at4); getsockname(m_socket, reinterpret_cast<sockaddr*>(&at4), &len); m_port = ntohs(at4.sin_port);
    }
    ~TcpListener() { Close(); }
    unsigned short Port() const { return m_port; }
    // Returns nullptr for a refused (non-local) peer; throws when closed.
    std::shared_ptr<Link> Accept() {
        sockaddr_storage from{}; int len = sizeof(from);
        const SOCKET s = accept(m_socket, reinterpret_cast<sockaddr*>(&from), &len);
        if (s == INVALID_SOCKET) throw std::runtime_error("Sync listener closed");
        auto* a = reinterpret_cast<sockaddr*>(&from);
        if (a->sa_family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(&reinterpret_cast<sockaddr_in6*>(a)->sin6_addr)) {
            sockaddr_in v4{}; v4.sin_family = AF_INET; std::memcpy(&v4.sin_addr, reinterpret_cast<sockaddr_in6*>(a)->sin6_addr.u.Byte + 12, 4);
            if (!LocalPeer(reinterpret_cast<sockaddr*>(&v4))) { closesocket(s); return nullptr; }
            return std::make_shared<SocketLink>(s, "lan " + Address(reinterpret_cast<sockaddr*>(&v4)));
        }
        if (!LocalPeer(a)) { closesocket(s); return nullptr; }
        return std::make_shared<SocketLink>(s, "lan " + Address(a));
    }
    void Close() { if (m_socket != INVALID_SOCKET) { closesocket(m_socket); m_socket = INVALID_SOCKET; } }
private:
    SOCKET m_socket = INVALID_SOCKET;
    unsigned short m_port = 0;
};

// UDP discovery: a device answers "HSS1?" with {"Proto":"HSS1","Device":..,"Name":..,"Port":..}.
// Discovery reveals only a random device id and a name the user chose; pairing still needs the code.
struct Found { std::string Address, Device, Name; unsigned short Port = TcpPort; };
inline std::vector<Found> Discover(int waitMs = 1500, unsigned short port = DiscoveryPort) {
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s == INVALID_SOCKET) throw std::runtime_error("Cannot search the network");
    BOOL on = TRUE; setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(port); to.sin_addr.s_addr = INADDR_BROADCAST;
    sendto(s, "HSS1?", 5, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK); sendto(s, "HSS1?", 5, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    std::vector<Found> out; const auto until = GetTickCount64() + waitMs;
    while (GetTickCount64() < until && out.size() < 32) {
        fd_set read; FD_ZERO(&read); FD_SET(s, &read); const auto left = until - GetTickCount64();
        timeval tv{static_cast<long>(left / 1000), static_cast<long>((left % 1000) * 1000)};
        if (select(0, &read, nullptr, nullptr, &tv) <= 0) break;
        char buffer[1024]; sockaddr_in from{}; int len = sizeof(from);
        const int n = recvfrom(s, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &len);
        if (n <= 0 || !LocalPeer(reinterpret_cast<sockaddr*>(&from))) continue;
        try {
            const auto j = nlohmann::json::parse(std::string(buffer, n));
            if (j.value("Proto", std::string{}) != "HSS1") continue;
            Found f{Address(reinterpret_cast<sockaddr*>(&from)), j.at("Device"), j.at("Name"), j.value("Port", TcpPort)};
            bool dup = false; for (const auto& o : out) dup = dup || o.Device == f.Device;
            if (!dup && f.Device.size() <= 64 && f.Name.size() <= 64) out.push_back(std::move(f));
        } catch (...) {}
    }
    closesocket(s);
    return out;
}
// Answers discovery probes until Close(). Run Serve() on its own thread.
class DiscoveryResponder {
public:
    DiscoveryResponder(std::string device, std::string name, unsigned short tcpPort, unsigned short port = DiscoveryPort)
        : m_reply(nlohmann::json{{"Proto", "HSS1"}, {"Device", std::move(device)}, {"Name", std::move(name)}, {"Port", tcpPort}}.dump()) {
        m_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (m_socket == INVALID_SOCKET) throw std::runtime_error("Cannot open discovery");
        sockaddr_in at{}; at.sin_family = AF_INET; at.sin_port = htons(port); at.sin_addr.s_addr = INADDR_ANY;
        if (bind(m_socket, reinterpret_cast<sockaddr*>(&at), sizeof(at))) { closesocket(m_socket); throw std::runtime_error("The discovery port is in use"); }
    }
    ~DiscoveryResponder() { Close(); }
    void Serve() {
        char buffer[64];
        while (m_socket != INVALID_SOCKET) {
            sockaddr_in from{}; int len = sizeof(from);
            const int n = recvfrom(m_socket, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &len);
            if (n < 0) { if (m_socket == INVALID_SOCKET) break; continue; }
            if (n == 5 && std::memcmp(buffer, "HSS1?", 5) == 0 && LocalPeer(reinterpret_cast<sockaddr*>(&from)))
                sendto(m_socket, m_reply.data(), static_cast<int>(m_reply.size()), 0, reinterpret_cast<sockaddr*>(&from), len);
        }
    }
    void Close() { const auto s = m_socket; m_socket = INVALID_SOCKET; if (s != INVALID_SOCKET) closesocket(s); }
private:
    std::string m_reply;
    SOCKET m_socket = INVALID_SOCKET;
};

// ---- Bluetooth (RFCOMM) ----
// Same Link over a Bluetooth socket. Devices must already be paired in Windows Bluetooth settings;
// Save Sync's own pairing (the six-digit code) still runs on top.
inline std::shared_ptr<Link> ConnectBluetooth(BTH_ADDR address) {
    const SOCKET s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM); if (s == INVALID_SOCKET) throw std::runtime_error("Bluetooth is unavailable on this PC");
    SOCKADDR_BTH to{}; to.addressFamily = AF_BTH; to.btAddr = address; to.serviceClassId = SaveSyncBluetoothService;
    if (connect(s, reinterpret_cast<sockaddr*>(&to), sizeof(to))) { closesocket(s); throw std::runtime_error("Could not reach that device over Bluetooth"); }
    return std::make_shared<SocketLink>(s, "bluetooth");
}
class BluetoothListener {
public:
    explicit BluetoothListener(const std::wstring& name = L"Helpy Save Sync") {
        m_socket = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM); if (m_socket == INVALID_SOCKET) throw std::runtime_error("Bluetooth is unavailable on this PC");
        SOCKADDR_BTH at{}; at.addressFamily = AF_BTH; at.port = BT_PORT_ANY;
        if (bind(m_socket, reinterpret_cast<sockaddr*>(&at), sizeof(at)) || listen(m_socket, 2)) { closesocket(m_socket); throw std::runtime_error("Cannot listen on Bluetooth"); }
        int len = sizeof(at); getsockname(m_socket, reinterpret_cast<sockaddr*>(&at), &len);
        // Advertise the service so phones can find it by its service class id.
        m_address.LocalAddr.lpSockaddr = reinterpret_cast<sockaddr*>(&m_bound); m_bound = at; m_address.LocalAddr.iSockaddrLength = sizeof(m_bound);
        m_address.iSocketType = SOCK_STREAM; m_address.iProtocol = BTHPROTO_RFCOMM;
        m_name = name; m_service.dwSize = sizeof(m_service); m_service.lpszServiceInstanceName = m_name.data();
        m_service.lpServiceClassId = const_cast<GUID*>(&SaveSyncBluetoothService); m_service.dwNameSpace = NS_BTH;
        m_service.dwNumberOfCsAddrs = 1; m_service.lpcsaBuffer = &m_address;
        if (WSASetServiceW(&m_service, RNRSERVICE_REGISTER, 0)) { closesocket(m_socket); throw std::runtime_error("Cannot advertise Save Sync over Bluetooth"); }
    }
    ~BluetoothListener() { Close(); }
    std::shared_ptr<Link> Accept() {
        SOCKADDR_BTH from{}; int len = sizeof(from);
        const SOCKET s = accept(m_socket, reinterpret_cast<sockaddr*>(&from), &len);
        if (s == INVALID_SOCKET) throw std::runtime_error("Bluetooth listener closed");
        return std::make_shared<SocketLink>(s, "bluetooth");
    }
    void Close() {
        if (m_socket == INVALID_SOCKET) return;
        WSASetServiceW(&m_service, RNRSERVICE_DELETE, 0); closesocket(m_socket); m_socket = INVALID_SOCKET;
    }
private:
    SOCKET m_socket = INVALID_SOCKET;
    SOCKADDR_BTH m_bound{};
    CSADDR_INFO m_address{};
    WSAQUERYSETW m_service{};
    std::wstring m_name;
};
}
