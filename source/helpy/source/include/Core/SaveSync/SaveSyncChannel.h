#pragma once
#include "Core/SaveSync/SaveSyncTransport.h"
#include "Core/SaveSync/SaveSyncStore.h"
#include <functional>

// Protocol HSS1 (Helpy Save Sync 1). See docs/experimental/HELPY-SAVE-SYNC.md.
//
// Pairing (first contact): both sides send an ECDH P-256 public key and a random nonce, then
// each screen shows the same six-digit code derived from the shared secret. The users compare
// the codes and confirm on both devices; only then is a 32-byte device key stored (DPAPI on
// Windows). A man in the middle would produce different codes on the two screens.
//
// Session: hello with fresh nonces, mutual HMAC proofs under the device key, then every frame is
// AES-256-GCM with per-direction keys and a strictly increasing counter (replays and reordering
// are rejected).
namespace PS::SaveSync {
inline constexpr const char* Proto = "HSS1";

// Six digits shown on both screens while pairing.
inline std::string PairCode(std::string_view shared, std::string_view transcript) {
    const auto h = Crypto::Hkdf(shared, transcript, "HSS1 pair code", 8);
    uint64_t v = 0; for (unsigned char c : h) v = v << 8 | c;
    char text[8]{}; std::snprintf(text, sizeof(text), "%06llu", static_cast<unsigned long long>(v % 1000000));
    return text;
}

class Channel {
public:
    Channel(std::shared_ptr<Link> link, std::string peer, std::string sendKey, std::string receiveKey)
        : m_link(std::move(link)), m_peer(std::move(peer)), m_send(std::move(sendKey)), m_receive(std::move(receiveKey)) {}
    const std::string& Peer() const { return m_peer; }
    Link& Raw() { return *m_link; }
    void Send(const Json& message) {
        const auto counter = m_sent++;
        std::string head(8, '\0'); for (int i = 0; i < 8; ++i) head[i] = char(counter >> (56 - 8 * i));
        WriteFrame(*m_link, head + Crypto::Seal(m_send, Nonce(counter), message.dump(), Proto));
    }
    Json Receive() {
        const auto frame = ReadFrame(*m_link);
        if (frame.size() < 24) throw std::runtime_error("Save sync message is malformed");
        uint64_t counter = 0; for (int i = 0; i < 8; ++i) counter = counter << 8 | static_cast<unsigned char>(frame[i]);
        if (counter != m_received) throw std::runtime_error("Save sync message was replayed or reordered");
        const auto plain = Crypto::Open(m_receive, Nonce(counter), std::string_view(frame).substr(8), Proto);
        ++m_received;
        auto message = Json::parse(plain);
        if (!message.is_object()) throw std::runtime_error("Save sync message is malformed");
        return message;
    }
    Json Call(const Json& request) {
        Send(request); auto reply = Receive();
        if (reply.value("Op", std::string{}) == "error") throw std::runtime_error("The other device: " + reply.value("Message", std::string("refused")));
        return reply;
    }
    void Close() { m_link->Close(); }
private:
    static std::string Nonce(uint64_t counter) { std::string n(12, '\0'); for (int i = 0; i < 8; ++i) n[4 + i] = char(counter >> (56 - 8 * i)); return n; }
    std::shared_ptr<Link> m_link;
    std::string m_peer, m_send, m_receive;
    uint64_t m_sent = 0, m_received = 0;
};

namespace Handshake {
inline Json Plain(Link& link) {
    const auto text = ReadFrame(link);
    if (text.size() > 16 * 1024) throw std::runtime_error("Save sync handshake is too large");
    auto j = Json::parse(text);
    if (!j.is_object() || j.value("Proto", std::string{}) != Proto) throw std::runtime_error("That device does not speak Helpy Save Sync");
    if (j.value("Op", std::string{}) == "error") throw std::runtime_error("The other device: " + j.value("Message", std::string("refused")));
    return j;
}
inline void Send(Link& link, Json j) { j["Proto"] = Proto; WriteFrame(link, j.dump()); }
inline void Fail(Link& link, const std::string& message) { try { Send(link, {{"Op", "error"}, {"Message", message}}); } catch (...) {} }
inline std::string Name(const Json& j) {
    const auto name = j.at("Name").get<std::string>();
    if (name.empty() || name.size() > 64 || std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; })) throw std::runtime_error("Invalid device name");
    return name;
}
inline std::string Session(const std::string& key, const std::string& nc, const std::string& ns, const char* direction) { return Crypto::Hkdf(key, nc + ns, std::string("HSS1 session ") + direction); }
inline std::string Proof(const std::string& key, const char* role, const std::string& nc, const std::string& ns, const std::string& client, const std::string& server) {
    return Crypto::Hex(Crypto::Hmac(key, std::string("HSS1 ") + role + '|' + nc + '|' + ns + '|' + client + '|' + server));
}
}

// Confirm callback: shows the code and the other device's name; returns true when the user
// confirmed the codes match. It may block (a dialog); the other side waits up to two minutes.
using ConfirmCode = std::function<bool(const std::string& code, const std::string& peerName)>;

// Client: pair with a device we have not paired with yet.
inline Device PairClient(Link& link, Store& store, const ConfirmCode& confirm) {
    Crypto::Ecdh ecdh; const auto nonce = Crypto::Random(16);
    Handshake::Send(link, {{"Op", "pair"}, {"Device", store.Self().Id}, {"Name", store.Self().Name}, {"Public", Crypto::Hex(ecdh.Public())}, {"Nonce", Crypto::Hex(nonce)}});
    const auto offer = Handshake::Plain(link);
    if (offer.value("Op", std::string{}) != "pair-offer") throw std::runtime_error("Unexpected pairing reply");
    const auto peer = offer.at("Device").get<std::string>(); const auto name = Handshake::Name(offer);
    if (!Token(peer) || peer == store.Self().Id) throw std::runtime_error("Invalid device id");
    const auto theirs = Crypto::Unhex(offer.at("Public").get<std::string>()), theirNonce = Crypto::Unhex(offer.at("Nonce").get<std::string>());
    if (theirNonce.size() != 16) throw std::runtime_error("Invalid pairing nonce");
    const auto shared = ecdh.Shared(theirs);
    const auto transcript = ecdh.Public() + theirs + nonce + theirNonce + store.Self().Id + "|" + peer;
    if (!confirm(PairCode(shared, transcript), name)) { Handshake::Fail(link, "Pairing was cancelled on the other device"); throw std::runtime_error("Pairing cancelled"); }
    const auto confirmKey = Crypto::Hkdf(shared, transcript, "HSS1 pair confirm");
    Handshake::Send(link, {{"Op", "pair-confirm"}, {"Proof", Crypto::Hex(Crypto::Hmac(confirmKey, "client"))}});
    const auto done = Handshake::Plain(link);
    if (done.value("Op", std::string{}) != "pair-done" || !Crypto::Equal(Crypto::Unhex(done.at("Proof").get<std::string>()), Crypto::Hmac(confirmKey, "server")))
        throw std::runtime_error("The other device did not confirm the code");
    Device device{peer, name, Crypto::Hkdf(shared, transcript, "HSS1 device key")};
    store.Pair(device);
    return device;
}
// Server side of PairClient, after reading the client's "pair" message.
inline Device PairServer(Link& link, Store& store, const Json& hello, const ConfirmCode& confirm) {
    const auto peer = hello.at("Device").get<std::string>(); const auto name = Handshake::Name(hello);
    if (!Token(peer) || peer == store.Self().Id) throw std::runtime_error("Invalid device id");
    const auto theirs = Crypto::Unhex(hello.at("Public").get<std::string>()), theirNonce = Crypto::Unhex(hello.at("Nonce").get<std::string>());
    if (theirNonce.size() != 16) throw std::runtime_error("Invalid pairing nonce");
    Crypto::Ecdh ecdh; const auto nonce = Crypto::Random(16);
    Handshake::Send(link, {{"Op", "pair-offer"}, {"Device", store.Self().Id}, {"Name", store.Self().Name}, {"Public", Crypto::Hex(ecdh.Public())}, {"Nonce", Crypto::Hex(nonce)}});
    const auto shared = ecdh.Shared(theirs);
    const auto transcript = theirs + ecdh.Public() + theirNonce + nonce + peer + "|" + store.Self().Id;
    const bool accepted = confirm(PairCode(shared, transcript), name);
    const auto reply = Handshake::Plain(link); // The client's confirmation (or its cancel error).
    const auto confirmKey = Crypto::Hkdf(shared, transcript, "HSS1 pair confirm");
    if (!accepted) { Handshake::Fail(link, "Pairing was cancelled on the other device"); throw std::runtime_error("Pairing cancelled"); }
    if (reply.value("Op", std::string{}) != "pair-confirm" || !Crypto::Equal(Crypto::Unhex(reply.at("Proof").get<std::string>()), Crypto::Hmac(confirmKey, "client")))
        { Handshake::Fail(link, "Codes did not match"); throw std::runtime_error("The other device did not confirm the code"); }
    Device device{peer, name, Crypto::Hkdf(shared, transcript, "HSS1 device key")};
    store.Pair(device);
    Handshake::Send(link, {{"Op", "pair-done"}, {"Proof", Crypto::Hex(Crypto::Hmac(confirmKey, "server"))}});
    return device;
}

// Client: open an encrypted session with a paired device.
inline Channel Connect(std::shared_ptr<Link> link, Store& store, const std::string& peer) {
    const auto device = store.Find(peer); if (!device) throw std::runtime_error("That device is not paired");
    const auto nc = Crypto::Random(16);
    Handshake::Send(*link, {{"Op", "hello"}, {"Device", store.Self().Id}, {"Nonce", Crypto::Hex(nc)}});
    const auto reply = Handshake::Plain(*link);
    if (reply.value("Op", std::string{}) != "hello" || reply.value("Device", std::string{}) != peer) throw std::runtime_error("A different device answered");
    const auto ns = Crypto::Unhex(reply.at("Nonce").get<std::string>()); if (ns.size() != 16) throw std::runtime_error("Invalid session nonce");
    if (!Crypto::Equal(Crypto::Unhex(reply.at("Proof").get<std::string>()), Crypto::Unhex(Handshake::Proof(device->Key, "server", nc, ns, store.Self().Id, peer))))
        throw std::runtime_error("That device could not prove it is the one you paired");
    Handshake::Send(*link, {{"Op", "auth"}, {"Proof", Handshake::Proof(device->Key, "client", nc, ns, store.Self().Id, peer)}});
    Channel channel(link, peer, Handshake::Session(device->Key, nc, ns, "c2s"), Handshake::Session(device->Key, nc, ns, "s2c"));
    if (channel.Receive().value("Op", std::string{}) != "ready") throw std::runtime_error("Session was refused");
    return channel;
}
// Server: answers pair or hello. Returns a channel for a session, or nullopt after a pairing.
inline std::optional<Channel> Accept(std::shared_ptr<Link> link, Store& store, const ConfirmCode& confirm) {
    const auto hello = Handshake::Plain(*link);
    const auto op = hello.value("Op", std::string{});
    if (op == "pair") { PairServer(*link, store, hello, confirm); return std::nullopt; }
    if (op != "hello") { Handshake::Fail(*link, "Unknown request"); throw std::runtime_error("Unknown save sync request"); }
    const auto peer = hello.at("Device").get<std::string>();
    const auto device = Token(peer) ? store.Find(peer) : std::nullopt;
    if (!device) { Handshake::Fail(*link, "This device is not paired. Pair it first."); throw std::runtime_error("An unpaired device tried to sync"); }
    const auto nc = Crypto::Unhex(hello.at("Nonce").get<std::string>()); if (nc.size() != 16) throw std::runtime_error("Invalid session nonce");
    const auto ns = Crypto::Random(16);
    Handshake::Send(*link, {{"Op", "hello"}, {"Device", store.Self().Id}, {"Nonce", Crypto::Hex(ns)}, {"Proof", Handshake::Proof(device->Key, "server", nc, ns, peer, store.Self().Id)}});
    const auto auth = Handshake::Plain(*link);
    if (auth.value("Op", std::string{}) != "auth" || !Crypto::Equal(Crypto::Unhex(auth.at("Proof").get<std::string>()), Crypto::Unhex(Handshake::Proof(device->Key, "client", nc, ns, peer, store.Self().Id))))
        throw std::runtime_error("A device failed to prove its pairing");
    Channel channel(link, peer, Handshake::Session(device->Key, nc, ns, "s2c"), Handshake::Session(device->Key, nc, ns, "c2s"));
    channel.Send({{"Op", "ready"}});
    return channel;
}
}
