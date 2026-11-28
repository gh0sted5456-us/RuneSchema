#pragma once
#include "Core/SaveSync/SaveSyncMerge.h"
#include <mutex>

// Local sync state under one folder (Helpy uses <RuneSchema data>/helpy/save-sync):
//   device.json          this device's id and name
//   devices.bin          paired devices and their keys, DPAPI-protected for this Windows user
//   base/<peer>/<collection>.json   the manifest agreed at the end of the last sync with that peer
//   base/<peer>/<collection>/<path> the file contents of that base (needed for JSON merges)
//   backups/<time>/<collection>/<path>  every file before Save Sync replaced or removed it
//   conflicts/<time>/<collection>/<path>.<peer>  the other device's copy when a file conflicted
namespace PS::SaveSync {
inline constexpr size_t MaxDevices = 16;

struct Device { std::string Id, Name, Key /* 32 raw bytes */; int64_t Paired = 0, LastSync = 0; };

inline std::string NowStamp() {
    SYSTEMTIME t{}; GetSystemTime(&t); char text[32]{};
    std::snprintf(text, sizeof(text), "%04u%02u%02uT%02u%02u%02u%03uZ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return text;
}
inline int64_t NowMillis() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// Writes through a temp file and an atomic rename, then reads it back.
inline void WriteAtomic(const fs::path& file, std::string_view data) {
    fs::create_directories(file.parent_path());
    if (Linked(file.parent_path()) || Linked(file)) throw std::runtime_error("Save sync refuses to write through a link");
    auto temp = file; temp += L".helpy-sync-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    { std::ofstream out(temp, std::ios::binary | std::ios::trunc); if (!out) throw std::runtime_error("Cannot write a save file");
      out.write(data.data(), static_cast<std::streamsize>(data.size())); out.flush(); if (!out) { out.close(); fs::remove(temp); throw std::runtime_error("Cannot write a save file"); } }
    if (!MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { fs::remove(temp); throw std::runtime_error("Cannot replace a save file"); }
    if (ReadFile(file) != data) throw std::runtime_error("A replaced save file did not read back correctly");
}

class Store {
public:
    explicit Store(fs::path root) : m_root(std::move(root)) {
        fs::create_directories(m_root);
        const auto file = m_root / "device.json";
        if (fs::exists(file)) {
            const auto j = Json::parse(ReadFile(file, 64 * 1024));
            m_self = {j.at("Id").get<std::string>(), j.at("Name").get<std::string>()};
            if (!Token(m_self.Id)) throw std::runtime_error("Invalid save sync device id");
        } else {
            wchar_t name[256]{}; DWORD size = 255; GetComputerNameW(name, &size);
            const auto wide = std::wstring(name, size); std::string utf8(WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()), nullptr, 0, nullptr, nullptr), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()), utf8.data(), int(utf8.size()), nullptr, nullptr);
            m_self = {"pc-" + Crypto::Hex(Crypto::Random(8)), utf8.empty() ? "Windows PC" : utf8};
            WriteAtomic(file, Json{{"Format", 1}, {"Id", m_self.Id}, {"Name", m_self.Name}}.dump(2));
        }
        Load();
    }
    const fs::path& Root() const { return m_root; }
    const Device& Self() const { return m_self; }
    void Rename(const std::string& name) {
        if (name.empty() || name.size() > 64) throw std::runtime_error("Device names are 1-64 characters");
        m_self.Name = name; WriteAtomic(m_root / "device.json", Json{{"Format", 1}, {"Id", m_self.Id}, {"Name", m_self.Name}}.dump(2));
    }

    std::vector<Device> Devices() const { std::lock_guard lock(m_mutex); std::vector<Device> out; for (const auto& [_, d] : m_devices) out.push_back(d); return out; }
    std::optional<Device> Find(const std::string& id) const { std::lock_guard lock(m_mutex); const auto f = m_devices.find(id); return f == m_devices.end() ? std::nullopt : std::optional<Device>(f->second); }
    void Pair(Device device) {
        if (!Token(device.Id) || device.Id == m_self.Id || device.Key.size() != 32 || device.Name.empty() || device.Name.size() > 64) throw std::runtime_error("Invalid paired device");
        std::lock_guard lock(m_mutex);
        if (!m_devices.contains(device.Id) && m_devices.size() >= MaxDevices) throw std::runtime_error("Up to 16 devices can be paired. Remove one first.");
        device.Paired = NowMillis(); m_devices[device.Id] = std::move(device); SaveLocked();
    }
    void Touch(const std::string& id) { std::lock_guard lock(m_mutex); if (auto f = m_devices.find(id); f != m_devices.end()) { f->second.LastSync = NowMillis(); SaveLocked(); } }
    // Forgetting a device removes its key and its bases; the files it synced stay.
    void Forget(const std::string& id) {
        std::lock_guard lock(m_mutex); m_devices.erase(id); SaveLocked();
        if (Token(id)) { std::error_code ec; fs::remove_all(m_root / "base" / id, ec); }
    }

    std::optional<Manifest> Base(const std::string& peer, const std::string& collection) const {
        const auto file = BaseFile(peer, collection); if (!fs::exists(file)) return std::nullopt;
        return FromJson(Json::parse(ReadFile(file, 16 << 20)));
    }
    std::string BaseContent(const std::string& peer, const std::string& collection, const std::string& path) const {
        if (!SafeRelative(path)) throw std::runtime_error("Invalid save path");
        const auto file = m_root / "base" / peer / collection / fs::u8path(path);
        return fs::exists(file) ? ReadFile(file) : std::string{};
    }
    // Records the agreed state. contents: path -> bytes for JSON collections (kept for later merges).
    void SetBase(const std::string& peer, const std::string& collection, const Manifest& manifest, const std::map<std::string, std::string>& contents = {}) {
        if (!Token(peer) || !Token(collection)) throw std::runtime_error("Invalid save sync base");
        const auto folder = m_root / "base" / peer / collection;
        std::error_code ec; fs::remove_all(folder, ec);
        for (const auto& [path, bytes] : contents) if (SafeRelative(path)) WriteAtomic(folder / fs::u8path(path), bytes);
        WriteAtomic(BaseFile(peer, collection), ToJson(manifest).dump());
    }
    // Copies a file aside before it is replaced or removed. Returns the backup path ("" if none).
    fs::path Backup(const std::string& stamp, const Collection& c, const std::string& path) const {
        const auto source = c.Root / fs::u8path(path);
        if (!fs::exists(source)) return {};
        const auto target = m_root / "backups" / stamp / c.Id / fs::u8path(path);
        WriteAtomic(target, ReadFile(source));
        return target;
    }
    fs::path Conflict(const std::string& stamp, const Collection& c, const std::string& path, const std::string& peer, std::string_view bytes) const {
        auto target = m_root / "conflicts" / stamp / c.Id / fs::u8path(path); target += fs::u8path("." + peer);
        WriteAtomic(target, bytes); return target;
    }

private:
    fs::path BaseFile(const std::string& peer, const std::string& collection) const { return m_root / "base" / peer / (collection + ".json"); }
    void Load() {
        const auto file = m_root / "devices.bin"; if (!fs::exists(file)) return;
        const auto j = Json::parse(Crypto::Protect(ReadFile(file, 1 << 20), true));
        for (const auto& d : j.at("Devices")) {
            Device device{d.at("Id"), d.at("Name"), Crypto::Unhex(d.at("Key").get<std::string>()), d.value("Paired", int64_t{}), d.value("LastSync", int64_t{})};
            if (Token(device.Id) && device.Key.size() == 32 && m_devices.size() < MaxDevices) m_devices[device.Id] = std::move(device);
        }
    }
    void SaveLocked() const {
        Json list = Json::array();
        for (const auto& [_, d] : m_devices) list.push_back({{"Id", d.Id}, {"Name", d.Name}, {"Key", Crypto::Hex(d.Key)}, {"Paired", d.Paired}, {"LastSync", d.LastSync}});
        WriteAtomic(m_root / "devices.bin", Crypto::Protect(Json{{"Format", 1}, {"Devices", list}}.dump()));
    }
    fs::path m_root;
    Device m_self;
    mutable std::mutex m_mutex;
    std::map<std::string, Device> m_devices;
};
}
