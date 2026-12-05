#pragma once
// Local LAN-only zero-telemetry Phone Sync Relay & Portable Save Bundle engine for Vault Sync.
// Serves the self-contained offline PWA over private RFC-1918 LAN sockets (port 47832) gated by a
// CSPRNG 6-digit PIN so a phone can pull/push Vault, Worlds (.sav), and Characters (.json) across
// multiple computers with zero cloud servers and zero data collection.

#include "Core/SaveSync/SaveSyncEngine.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace PS::SaveSync {

inline constexpr unsigned short PhoneRelayPort = 47832;
inline constexpr size_t MaxRelayHttpBody = 64u << 20; // 64 MiB max bundle upload

struct BundleApplySummary {
    size_t Updated = 0;
    size_t Merged = 0;
    size_t SkippedSame = 0;
    std::string Stamp;
};

namespace PhoneDetail {

inline std::string GenerateSixDigitPin() {
    const auto rnd = Crypto::Random(4);
    const uint32_t v = (static_cast<uint32_t>(rnd[0]) << 24)
        | (static_cast<uint32_t>(rnd[1]) << 16)
        | (static_cast<uint32_t>(rnd[2]) << 8)
        | static_cast<uint32_t>(rnd[3]);
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%06u", v % 1000000u);
    return buf;
}

inline bool ConstantTimeEquals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

// Union-merges recovery-vault.json by VaultId so items deposited on PC A and PC B never overwrite each other.
inline std::optional<std::string> TryMergeVaultJson(std::string_view localBytes, std::string_view incomingBytes) {
    try {
        auto localDoc = Json::parse(localBytes);
        const auto incDoc = Json::parse(incomingBytes);
        if (!localDoc.is_object() || !incDoc.is_object()) return std::nullopt;
        if (!localDoc.contains("Items") || !localDoc["Items"].is_array()
            || !incDoc.contains("Items") || !incDoc["Items"].is_array()) {
            return std::nullopt;
        }
        int boxCount = std::max(localDoc.value("BoxCount", 1), incDoc.value("BoxCount", 1));
        Json boxNames = localDoc.value("BoxNames", Json::array());
        if (incDoc.contains("BoxNames") && incDoc["BoxNames"].is_array()) {
            const auto& incNames = incDoc["BoxNames"];
            while (boxNames.size() < incNames.size()) boxNames.push_back("");
            for (size_t i = 0; i < incNames.size(); ++i) {
                if (boxNames[i].get<std::string>().empty() && incNames[i].is_string())
                    boxNames[i] = incNames[i];
            }
        }

        std::set<std::string> seenIds;
        std::set<std::pair<int, int>> usedSlots;
        Json mergedItems = Json::array();
        for (const auto& item : localDoc["Items"]) {
            if (!item.is_object()) continue;
            const auto id = item.value("VaultId", std::string{});
            if (!id.empty()) seenIds.insert(id);
            usedSlots.insert({item.value("Box", 0), item.value("Slot", 0)});
            mergedItems.push_back(item);
        }
        for (auto item : incDoc["Items"]) {
            if (!item.is_object()) continue;
            const auto id = item.value("VaultId", std::string{});
            if (!id.empty() && seenIds.contains(id)) {
                // Update custom tags / ledger metadata if enriched on incoming copy
                for (auto& existing : mergedItems) {
                    if (existing.value("VaultId", std::string{}) == id) {
                        if (item.contains("CustomTags") && item["CustomTags"].is_array()) {
                            std::set<std::string> tags;
                            Json tagArr = Json::array();
                            for (const auto& src : {existing.value("CustomTags", Json::array()), item["CustomTags"]}) {
                                for (const auto& t : src) {
                                    if (t.is_string() && tags.insert(t.get<std::string>()).second) tagArr.push_back(t);
                                }
                            }
                            existing["CustomTags"] = std::move(tagArr);
                        }
                        for (const char* k : {"DisplayName", "Description", "Category", "GameTags", "LedgerIconFile", "IconPath", "AssetPath", "ModName"}) {
                            if ((!existing.contains(k) || existing[k].get<std::string>().empty())
                                && item.contains(k) && item[k].is_string() && !item[k].get<std::string>().empty()) {
                                existing[k] = item[k];
                            }
                        }
                        break;
                    }
                }
                continue;
            }
            int box = std::max(0, item.value("Box", 0));
            int slot = std::clamp(item.value("Slot", 0), 0, 59);
            if (usedSlots.contains({box, slot})) {
                bool placed = false;
                for (int b = box; b < std::max(boxCount, 64) && !placed; ++b) {
                    for (int s = 0; s < 60; ++s) {
                        if (!usedSlots.contains({b, s})) {
                            box = b; slot = s; placed = true;
                            boxCount = std::max(boxCount, b + 1);
                            break;
                        }
                    }
                }
            }
            item["Box"] = box;
            item["Slot"] = slot;
            if (!id.empty()) seenIds.insert(id);
            usedSlots.insert({box, slot});
            mergedItems.push_back(std::move(item));
        }
        localDoc["BoxCount"] = boxCount;
        localDoc["BoxNames"] = std::move(boxNames);
        localDoc["Items"] = std::move(mergedItems);
        return localDoc.dump(2);
    } catch (...) {
        return std::nullopt;
    }
}

inline std::optional<std::string> TryMergeJsonObjects(std::string_view localBytes, std::string_view incomingBytes) {
    try {
        auto a = Json::parse(localBytes);
        const auto b = Json::parse(incomingBytes);
        if (!a.is_object() || !b.is_object()) return std::nullopt;
        for (const auto& [k, v] : b.items()) {
            if (!a.contains(k) || a[k].is_null()) a[k] = v;
            else if (a[k].is_object() && v.is_object()) {
                for (const auto& [sk, sv] : v.items()) a[k][sk] = sv;
            } else {
                a[k] = v;
            }
        }
        return a.dump(2);
    } catch (...) {
        return std::nullopt;
    }
}

inline constexpr const char* ManifestJson = R"JSON({
  "name": "RuneSchema Vault Sync",
  "short_name": "Vault Sync",
  "description": "Zero-telemetry local LAN save & Vault carrier for RuneSchema.",
  "start_url": "/",
  "display": "standalone",
  "background_color": "#12100e",
  "theme_color": "#141210"
})JSON";

inline constexpr const char* ServiceWorkerJs = R"JS(
const CACHE = 'rs-vault-sync-v1';
self.addEventListener('install', e => {
  e.waitUntil(caches.open(CACHE).then(c => c.addAll(['/', '/manifest.json'])).then(() => self.skipWaiting()));
});
self.addEventListener('activate', e => { e.waitUntil(self.clients.claim()); });
self.addEventListener('fetch', e => {
  const u = new URL(e.request.url);
  if (u.pathname.startsWith('/api/')) return;
  e.respondWith(fetch(e.request).then(r => {
    const copy = r.clone();
    caches.open(CACHE).then(c => c.put(e.request, copy));
    return r;
  }).catch(() => caches.match(e.request)));
});
)JS";

inline constexpr const char* AppHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="theme-color" content="#141210">
<meta name="apple-mobile-web-app-capable" content="yes">
<link rel="manifest" href="/manifest.json">
<title>RuneSchema Vault Sync</title>
<style>
:root{--bg:#12100e;--panel:#1c1916;--alt:#25211c;--bdr:#3c3428;--gold:#d9ac59;--gold2:#f0c978;--txt:#ece6dc;--mut:#9e9588;--ok:#5ec27e;--err:#e06256}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;padding:14px 14px 28px;background:radial-gradient(circle at top,#1f1a14 0%,var(--bg) 65%);color:var(--txt);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;line-height:1.45}
.wrap{max-width:560px;margin:0 auto}
header{text-align:center;padding:10px 0 6px}
.mark{font-weight:800;letter-spacing:.08em;font-size:1.32rem;color:var(--gold2)}.mark span{color:var(--mut)}
.pill{display:inline-block;margin-top:5px;padding:3px 10px;border-radius:999px;background:rgba(94,194,126,.12);border:1px solid rgba(94,194,126,.35);color:var(--ok);font-size:.75rem;font-weight:600}
.card{background:var(--panel);border:1px solid var(--bdr);border-radius:12px;padding:14px;margin:11px 0}
h2{margin:0 0 6px;font-size:.94rem;color:var(--gold);letter-spacing:.03em;text-transform:uppercase}
p.sub{margin:0 0 9px;font-size:.83rem;color:var(--mut)}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
input[type=text],select{flex:1;min-width:115px;background:var(--alt);color:var(--txt);border:1px solid var(--bdr);border-radius:8px;padding:9px 10px;font-size:.92rem}
button,.fbtn{background:var(--alt);color:var(--txt);border:1px solid var(--bdr);border-radius:8px;padding:9px 12px;font-size:.88rem;font-weight:600;cursor:pointer;display:inline-block}
button.pri{background:linear-gradient(180deg,#cda04f,#a97d31);color:#14100a;border-color:var(--gold2)}
button.err{color:var(--err);border-color:rgba(224,98,86,.4)}
button:disabled{opacity:.45}
.pc{background:var(--alt);border:1px solid var(--bdr);border-radius:9px;padding:10px;margin-top:8px}
.stat{background:var(--alt);border-radius:8px;padding:10px;font-size:.85rem;border:1px dashed var(--bdr);margin-bottom:9px}
.checks{display:flex;gap:12px;flex-wrap:wrap;margin:8px 0;font-size:.85rem}
#st{padding:9px 12px;border-radius:8px;font-size:.87rem;margin:9px 0;background:var(--alt);border-left:3px solid var(--gold);display:none}
footer{text-align:center;font-size:.75rem;color:var(--mut);margin-top:14px}
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div class="mark"><span>{</span>RUNESCHEMA<span>}</span> VAULT SYNC</div>
    <div><span class="pill">100% Local LAN &middot; Zero Data Collected &middot; Pocket Carrier</span></div>
  </header>
  <div id="st"></div>
  <div class="card">
    <h2>1. Pocket Save Carrier (On This Phone)</h2>
    <p class="sub">Pull your Vault, Worlds, and Characters onto this phone, then push them to any other PC on your Wi-Fi.</p>
    <div class="stat" id="ps">Pocket storage is empty. Pull from a PC below or load a bundle file.</div>
    <div class="checks">
      <label><input type="checkbox" id="cV" checked> Vault &amp; Icons</label>
      <label><input type="checkbox" id="cW" checked> Worlds (.sav)</label>
      <label><input type="checkbox" id="cC" checked> Characters (.json)</label>
    </div>
    <div class="row">
      <button onclick="expFile()" id="bExp" disabled>Save to Files</button>
      <label class="fbtn">Load File<input type="file" accept=".json,.rsvaultsync" style="display:none" onchange="impFile(event)"></label>
      <button class="err" onclick="clr()" id="bClr" disabled>Clear</button>
    </div>
  </div>
  <div class="card">
    <h2>2. Computers on Local LAN</h2>
    <p class="sub">Add each PC's LAN address and 6-digit PIN from <strong>Helpy &rarr; Vault &rarr; Vault Sync</strong>.</p>
    <div class="row" style="margin-bottom:8px">
      <input type="text" id="hIn" placeholder="192.168.1.42:47832">
      <input type="text" id="pIn" placeholder="6-digit PIN" inputmode="numeric" maxlength="8" style="max-width:120px">
      <button class="pri" onclick="addPc()">Add PC</button>
    </div>
    <div id="pcs"></div>
  </div>
  <div class="card">
    <h2>3. Direct PC &rarr; PC Relay</h2>
    <p class="sub">Move saves directly between two online LAN computers in one tap.</p>
    <div class="row">
      <select id="sA"></select><span style="color:var(--gold);font-weight:700">&rarr;</span><select id="sB"></select>
      <button class="pri" onclick="bridge()">Sync A &rarr; B</button>
    </div>
  </div>
  <footer>Zero accounts, zero cloud servers, zero telemetry. Everything stays on your phone &amp; private LAN.</footer>
</div>
<script>
const DB='rs_vault_sync_v1';let pkt=null,pcs=[];
const esc=s=>String(s||'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
function msg(t,err){const e=document.getElementById('st');e.style.display='block';e.style.borderLeftColor=err?'var(--err)':'var(--gold)';e.textContent=t;}
function odb(){return new Promise((ok,no)=>{const r=indexedDB.open(DB,1);r.onupgradeneeded=()=>{if(!r.result.objectStoreNames.contains('k'))r.result.createObjectStore('k');};r.onsuccess=()=>ok(r.result);r.onerror=()=>no(r.error);});}
async function dg(k){const d=await odb();return new Promise((ok,no)=>{const q=d.transaction('k','readonly').objectStore('k').get(k);q.onsuccess=()=>ok(q.result);q.onerror=()=>no(q.error);});}
async function ds(k,v){const d=await odb();return new Promise((ok,no)=>{const t=d.transaction('k','readwrite');t.objectStore('k').put(v,k);t.oncomplete=()=>ok();t.onerror=()=>no(t.error);});}
function norm(h){h=(h||'').trim().replace(/^https?:\/\//i,'').replace(/\/+$/,'');return h&&!h.includes(':')?h+':47832':h;}
function filt(b){const w=new Set();if(document.getElementById('cV').checked){w.add('helpy.vault');w.add('helpy.vault_icons');}if(document.getElementById('cW').checked){w.add('helpy.worlds');w.add('helpy.portable_worlds');}if(document.getElementById('cC').checked){w.add('helpy.characters');w.add('helpy.portable_characters');}return Object.assign({},b,{Collections:(b.Collections||[]).filter(c=>w.has(c.Id)||!c.Id.startsWith('helpy.'))});}
function drawPkt(){const el=document.getElementById('ps'),has=!!(pkt&&Array.isArray(pkt.Collections));document.getElementById('bExp').disabled=!has;document.getElementById('bClr').disabled=!has;if(!has){el.textContent='Pocket storage is empty. Pull from a PC below or load a bundle file.';return;}let n=0,sz=0,parts=[];for(const c of pkt.Collections){const l=(c.Files||[]).length;n+=l;for(const f of(c.Files||[]))sz+=(f.Size||0);if(l)parts.push(c.Title+': '+l);}el.innerHTML='<strong>Snapshot from '+esc(pkt.SourceName||'PC')+'</strong> ('+n+' files, '+(sz/1024).toFixed(1)+' KB)<br><span style="color:var(--mut)">'+esc(parts.join(' · ')||'Empty')+'</span>';}
function drawPcs(){const l=document.getElementById('pcs'),a=document.getElementById('sA'),b=document.getElementById('sB');l.innerHTML='';a.innerHTML='';b.innerHTML='';if(!pcs.length){l.innerHTML='<div style="color:var(--mut);font-size:.84rem">No computers added yet.</div>';return;}pcs.forEach((p,i)=>{const d=document.createElement('div');d.className='pc';d.innerHTML='<div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:7px"><div><strong>'+esc(p.name||p.host)+'</strong><div style="font-size:.79rem;color:var(--mut);font-family:monospace">'+esc(p.host)+'</div></div><button class="err" onclick="rmPc('+i+')">Remove</button></div><div class="row"><button class="pri" onclick="pull('+i+')">Pull &rarr; Phone</button><button onclick="push('+i+')">Push Phone &rarr; PC</button></div>';l.appendChild(d);a.add(new Option((p.name||p.host),i));b.add(new Option((p.name||p.host),i));});if(pcs.length>1)b.selectedIndex=1;}
async function addPc(ho,po){const host=norm(ho||document.getElementById('hIn').value),pin=(po||document.getElementById('pIn').value||'').trim();if(!host||!pin){msg('Enter PC address and 6-digit PIN.',true);return;}let name=host;try{const r=await fetch('http://'+host+'/api/info',{headers:{'X-Vault-Pin':pin}}),j=await r.json();if(!r.ok||!j.Ok)throw new Error(j.Message||'Invalid PIN');name=j.Name||host;msg('Connected to '+name+'.',false);}catch(e){msg('Saved '+host+' ('+e.message+').',true);}const ix=pcs.findIndex(x=>x.host===host);if(ix>=0)pcs[ix]={host,pin,name};else pcs.push({host,pin,name});document.getElementById('hIn').value='';document.getElementById('pIn').value='';await ds('pcs',pcs);drawPcs();}
async function rmPc(i){pcs.splice(i,1);await ds('pcs',pcs);drawPcs();}
async function pull(i){const p=pcs[i];if(!p)return;msg('Pulling saves from '+(p.name||p.host)+'...');try{const r=await fetch('http://'+p.host+'/api/bundle',{headers:{'X-Vault-Pin':p.pin}}),j=await r.json();if(!r.ok||!j.Ok)throw new Error(j.Message||'Pull failed');pkt=j.Bundle;if(pkt&&pkt.SourceName)p.name=pkt.SourceName;await ds('pkt',pkt);await ds('pcs',pcs);drawPkt();drawPcs();msg('Pulled saves from '+(p.name||p.host)+' onto phone.',false);}catch(e){msg('Pull failed: '+e.message,true);}}
async function push(i){const p=pcs[i];if(!p)return;if(!pkt){msg('Pull saves onto phone first.',true);return;}msg('Pushing saves to '+(p.name||p.host)+'...');try{const r=await fetch('http://'+p.host+'/api/bundle',{method:'POST',headers:{'Content-Type':'application/json','X-Vault-Pin':p.pin},body:JSON.stringify(filt(pkt))}),j=await r.json();if(!r.ok||!j.Ok)throw new Error(j.Message||'Push failed');msg('Synced to '+(p.name||p.host)+': '+(j.Updated||0)+' updated, '+(j.Merged||0)+' merged.',false);}catch(e){msg('Push failed: '+e.message,true);}}
async function bridge(){const a=parseInt(document.getElementById('sA').value,10),b=parseInt(document.getElementById('sB').value,10);if(isNaN(a)||isNaN(b)||a===b){msg('Select two different computers.',true);return;}await pull(a);if(pkt)await push(b);}
function expFile(){if(!pkt)return;const bl=new Blob([JSON.stringify(filt(pkt),null,2)],{type:'application/json'}),a=document.createElement('a');a.href=URL.createObjectURL(bl);a.download='RuneSchema-VaultSync-'+(pkt.SourceName||'Saves')+'.rsvaultsync.json';a.click();}
async function impFile(ev){const f=ev.target.files&&ev.target.files[0];if(!f)return;try{const j=JSON.parse(await f.text()),b=j.Bundle||j;if(b.Schema!=='runeschema.vaultsync.bundle.v1')throw new Error('Invalid bundle');pkt=b;await ds('pkt',pkt);drawPkt();msg('Loaded '+f.name+'.',false);}catch(e){msg(e.message,true);}ev.target.value='';}
async function clr(){pkt=null;await ds('pkt',null);drawPkt();msg('Cleared phone pocket storage.',false);}
(async()=>{try{if('serviceWorker'in navigator&&location.protocol.startsWith('http'))navigator.serviceWorker.register('/sw.js').catch(()=>{});pkt=await dg('pkt')||null;pcs=await dg('pcs')||[];drawPkt();drawPcs();const hp=new URLSearchParams((location.hash||'').replace(/^#/,'')).get('pin');if(location.host&&hp){history.replaceState(null,'',location.pathname);await addPc(location.host,hp);}}catch(e){drawPkt();drawPcs();}})();
</script>
</body>
</html>)HTML";

} // namespace PhoneDetail

inline Json ExportSaveBundle(const Store& store, const Collections& collections) {
    Json cols = Json::array();
    for (const auto& c : collections.All()) {
        Json files = Json::array();
        try {
            const auto manifest = Scan(c);
            for (const auto& [relPath, entry] : manifest) {
                const auto bytes = ReadFile(c.Root / fs::u8path(relPath));
                if (Detail::Sha(bytes) != entry.Sha256) continue;
                files.push_back({
                    {"Path", relPath},
                    {"Size", entry.Size},
                    {"Modified", entry.Modified},
                    {"Sha256", entry.Sha256},
                    {"Data", Base64(bytes)}
                });
            }
        } catch (...) {}
        cols.push_back({
            {"Id", c.Id},
            {"Owner", c.Owner},
            {"Title", c.Title},
            {"JsonMerge", c.JsonMerge},
            {"Files", std::move(files)}
        });
    }
    return {
        {"Schema", "runeschema.vaultsync.bundle.v1"},
        {"SourceDevice", store.Self().Id},
        {"SourceName", store.Self().Name},
        {"Stamp", NowStamp()},
        {"Collections", std::move(cols)}
    };
}

inline BundleApplySummary ApplySaveBundle(
    const Store& store,
    const Collections& collections,
    const Json& bundle,
    const std::function<bool(const Collection&)>& canWrite) {
    if (!bundle.is_object() || bundle.value("Schema", std::string{}) != "runeschema.vaultsync.bundle.v1"
        || !bundle.contains("Collections") || !bundle["Collections"].is_array()) {
        throw std::runtime_error("Invalid RuneSchema Vault Sync bundle");
    }
    BundleApplySummary summary;
    summary.Stamp = NowStamp();
    for (const auto& colJson : bundle["Collections"]) {
        if (!colJson.is_object()) continue;
        const auto id = colJson.value("Id", std::string{});
        const auto localOpt = collections.Find(id);
        if (!localOpt) continue;
        const auto& c = *localOpt;
        if (!colJson.contains("Files") || !colJson["Files"].is_array() || colJson["Files"].empty()) continue;
        if (!canWrite(c)) throw std::runtime_error("Close Dragonwilds on this PC before importing or syncing saves");

        std::error_code ec;
        fs::create_directories(c.Root, ec);
        for (const auto& f : colJson["Files"]) {
            if (!f.is_object()) continue;
            const auto rel = f.value("Path", std::string{});
            if (!SafeRelative(rel)) throw std::runtime_error("Unsafe relative path in save bundle");
            const auto decoded = Unbase64(f.at("Data").get<std::string>());
            if (decoded.size() > MaxFileBytes) throw std::runtime_error("Save file exceeds size limit");
            const auto sha = Detail::Sha(decoded);
            if (f.contains("Sha256") && f["Sha256"].is_string() && f["Sha256"].get<std::string>() != sha) {
                throw std::runtime_error("Save file SHA-256 mismatch in bundle");
            }

            const auto dst = c.Root / fs::u8path(rel);
            if (fs::exists(dst, ec)) {
                if (Linked(dst)) throw std::runtime_error("Refusing symlinked destination file");
                const auto currentBytes = ReadFile(dst);
                if (Detail::Sha(currentBytes) == sha) {
                    ++summary.SkippedSame;
                    continue;
                }
                store.Backup(summary.Stamp, c, rel);
                if (c.JsonMerge) {
                    if (rel == "recovery-vault.json") {
                        if (const auto merged = PhoneDetail::TryMergeVaultJson(currentBytes, decoded)) {
                            WriteAtomic(dst, *merged);
                            ++summary.Merged;
                            continue;
                        }
                    } else if (const auto merged = PhoneDetail::TryMergeJsonObjects(currentBytes, decoded)) {
                        WriteAtomic(dst, *merged);
                        ++summary.Merged;
                        continue;
                    }
                }
            }
            WriteAtomic(dst, decoded);
            ++summary.Updated;
        }
    }
    return summary;
}

class PhoneRelayServer {
public:
    PhoneRelayServer(
        Store& store,
        Collections& collections,
        std::function<bool()> isGameRunning,
        unsigned short port = PhoneRelayPort,
        bool loopbackOnly = false,
        std::function<void()> beforeExport = {},
        std::function<void()> afterImport = {})
        : m_store(store)
        , m_collections(collections)
        , m_isGameRunning(std::move(isGameRunning))
        , m_beforeExport(std::move(beforeExport))
        , m_afterImport(std::move(afterImport))
        , m_pin(PhoneDetail::GenerateSixDigitPin())
        , m_listener(port, loopbackOnly) {
        m_thread = std::thread([this] { ServeLoop(); });
    }

    ~PhoneRelayServer() { Close(); }

    unsigned short Port() const { return m_listener.Port(); }
    const std::string& Pin() const { return m_pin; }

    void RegeneratePin() {
        std::lock_guard lock(m_pinMutex);
        m_pin = PhoneDetail::GenerateSixDigitPin();
    }

    std::string CurrentPin() const {
        std::lock_guard lock(m_pinMutex);
        return m_pin;
    }

    void Close() {
        if (m_closed.exchange(true)) return;
        m_listener.Close();
        if (m_thread.joinable()) m_thread.join();
        std::vector<std::shared_ptr<Link>> openLinks;
        {
            std::lock_guard lock(m_clientMutex);
            for (const auto& w : m_activeLinks) {
                if (auto sp = w.lock()) openLinks.push_back(std::move(sp));
            }
        }
        for (auto& l : openLinks) l->Close();
        std::unique_lock lock(m_clientMutex);
        m_clientCv.wait(lock, [this] { return m_activeClients == 0; });
    }

private:
    static constexpr int MaxConcurrentClients = 16;
    Store& m_store;
    Collections& m_collections;
    std::function<bool()> m_isGameRunning;
    std::function<void()> m_beforeExport;
    std::function<void()> m_afterImport;
    mutable std::mutex m_pinMutex;
    std::mutex m_bundleMutex;
    std::mutex m_clientMutex;
    std::condition_variable m_clientCv;
    int m_activeClients = 0;
    std::vector<std::weak_ptr<Link>> m_activeLinks;
    std::string m_pin;
    TcpListener m_listener;
    std::atomic<bool> m_closed{false};
    std::thread m_thread;

    static std::string LowerAscii(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    static void SendHttp(Link& link, int status, const char* statusText, const char* contentType, std::string_view body) {
        std::string head = "HTTP/1.1 " + std::to_string(status) + " " + statusText + "\r\n"
            "Content-Type: " + std::string(contentType) + "\r\n"
            "Content-Length: " + std::to_string(body.size()) + "\r\n"
            "Connection: close\r\n"
            "Cache-Control: no-store\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
            "Access-Control-Allow-Headers: Content-Type, X-Vault-Pin\r\n"
            "Access-Control-Allow-Private-Network: true\r\n"
            "\r\n";
        link.Write(head);
        if (!body.empty()) link.Write(body);
    }

    void HandleClient(std::shared_ptr<Link> link) {
        try {
            // Mobile browsers open idle speculative preconnect sockets alongside the real HTTP request.
            // Use a short 5s header read timeout so idle preconnects retire quickly without blocking.
            link->SetTimeout(5000);
            std::string rawHeader;
            rawHeader.reserve(1024);
            while (rawHeader.size() < 8192) {
                char c = 0;
                link->ReadExact(&c, 1);
                rawHeader.push_back(c);
                if (rawHeader.size() >= 4 && rawHeader.compare(rawHeader.size() - 4, 4, "\r\n\r\n") == 0) break;
            }
            link->SetTimeout(30000);
            if (rawHeader.size() >= 8192) {
                SendHttp(*link, 400, "Bad Request", "application/json", R"({"Ok":false,"Message":"Header too large"})");
                return;
            }

            const auto firstLineEnd = rawHeader.find("\r\n");
            const std::string reqLine = rawHeader.substr(0, firstLineEnd);
            const auto sp1 = reqLine.find(' ');
            const auto sp2 = (sp1 == std::string::npos) ? std::string::npos : reqLine.find(' ', sp1 + 1);
            if (sp1 == std::string::npos || sp2 == std::string::npos) return;
            const std::string method = reqLine.substr(0, sp1);
            std::string path = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
            if (const auto q = path.find('?'); q != std::string::npos) path = path.substr(0, q);

            size_t contentLen = 0;
            std::string clientPin;
            std::size_t pos = firstLineEnd + 2;
            while (pos < rawHeader.size()) {
                const auto next = rawHeader.find("\r\n", pos);
                if (next == std::string::npos || next == pos) break;
                const std::string line = rawHeader.substr(pos, next - pos);
                pos = next + 2;
                const auto colon = line.find(':');
                if (colon == std::string::npos) continue;
                const std::string key = LowerAscii(line.substr(0, colon));
                std::string val = line.substr(colon + 1);
                while (!val.empty() && std::isspace(static_cast<unsigned char>(val.front()))) val.erase(val.begin());
                while (!val.empty() && std::isspace(static_cast<unsigned char>(val.back()))) val.pop_back();
                if (key == "content-length") contentLen = static_cast<size_t>(std::strtoull(val.c_str(), nullptr, 10));
                else if (key == "x-vault-pin") clientPin = val;
            }

            if (method == "OPTIONS") {
                SendHttp(*link, 204, "No Content", "text/plain", {});
                return;
            }
            if (contentLen > MaxRelayHttpBody) {
                SendHttp(*link, 413, "Payload Too Large", "application/json", R"({"Ok":false,"Message":"Bundle exceeds 64 MiB limit"})");
                return;
            }
            std::string body(contentLen, '\0');
            if (contentLen > 0) link->ReadExact(body.data(), contentLen);

            if (method == "GET" && (path == "/" || path == "/index.html")) {
                SendHttp(*link, 200, "OK", "text/html; charset=utf-8", PhoneDetail::AppHtml);
                return;
            }
            if (method == "GET" && path == "/manifest.json") {
                SendHttp(*link, 200, "OK", "application/manifest+json; charset=utf-8", PhoneDetail::ManifestJson);
                return;
            }
            if (method == "GET" && path == "/sw.js") {
                SendHttp(*link, 200, "OK", "application/javascript; charset=utf-8", PhoneDetail::ServiceWorkerJs);
                return;
            }
            if (method == "GET" && path == "/api/ping") {
                const Json ping = {{"Ok", true}, {"Proto", "RSVS1"}, {"Device", m_store.Self().Id}, {"Name", m_store.Self().Name}};
                SendHttp(*link, 200, "OK", "application/json", ping.dump());
                return;
            }

            if (!PhoneDetail::ConstantTimeEquals(clientPin, CurrentPin())) {
                SendHttp(*link, 401, "Unauthorized", "application/json", R"({"Ok":false,"Message":"Invalid 6-digit PIN. Check Helpy -> Vault -> Vault Sync."})");
                return;
            }

            if (method == "GET" && path == "/api/info") {
                std::lock_guard bundleLock(m_bundleMutex);
                if (m_beforeExport) { try { m_beforeExport(); } catch (...) {} }
                Json cols = Json::array();
                for (const auto& c : m_collections.All()) {
                    size_t fileCount = 0;
                    try { fileCount = Scan(c).size(); } catch (...) {}
                    cols.push_back({{"Id", c.Id}, {"Title", c.Title}, {"Files", fileCount}});
                }
                const Json info = {
                    {"Ok", true},
                    {"Device", m_store.Self().Id},
                    {"Name", m_store.Self().Name},
                    {"GameRunning", m_isGameRunning()},
                    {"Collections", std::move(cols)}
                };
                SendHttp(*link, 200, "OK", "application/json", info.dump());
                return;
            }
            if (method == "GET" && path == "/api/bundle") {
                std::lock_guard bundleLock(m_bundleMutex);
                if (m_beforeExport) { try { m_beforeExport(); } catch (...) {} }
                const Json reply = {{"Ok", true}, {"Bundle", ExportSaveBundle(m_store, m_collections)}};
                SendHttp(*link, 200, "OK", "application/json", reply.dump());
                return;
            }
            if (method == "POST" && path == "/api/bundle") {
                std::lock_guard bundleLock(m_bundleMutex);
                const auto incoming = Json::parse(body);
                const auto& bundleObj = incoming.contains("Bundle") ? incoming["Bundle"] : incoming;
                const auto res = ApplySaveBundle(m_store, m_collections, bundleObj,
                    [this](const Collection& c) {
                        if (c.Id == "helpy.vault" || c.Id == "helpy.vault_icons") return true;
                        return !m_isGameRunning();
                    });
                if (m_afterImport && (res.Updated > 0 || res.Merged > 0)) {
                    try { m_afterImport(); } catch (...) {}
                }
                const Json reply = {
                    {"Ok", true},
                    {"Updated", res.Updated},
                    {"Merged", res.Merged},
                    {"SkippedSame", res.SkippedSame},
                    {"Stamp", res.Stamp}
                };
                SendHttp(*link, 200, "OK", "application/json", reply.dump());
                return;
            }
            SendHttp(*link, 404, "Not Found", "application/json", R"({"Ok":false,"Message":"Not found"})");
        } catch (const std::exception& e) {
            try {
                const Json err = {{"Ok", false}, {"Message", std::string(e.what()).substr(0, 280)}};
                SendHttp(*link, 400, "Bad Request", "application/json", err.dump());
            } catch (...) {}
        }
        link->Close();
    }

    void ServeLoop() {
        while (!m_closed.load()) {
            std::shared_ptr<Link> link;
            try { link = m_listener.Accept(); } catch (...) { return; }
            if (!link) continue;
            {
                std::lock_guard lock(m_clientMutex);
                std::erase_if(m_activeLinks, [](const std::weak_ptr<Link>& w) { return w.expired(); });
                if (m_closed.load() || m_activeClients >= MaxConcurrentClients) {
                    link->Close();
                    continue;
                }
                ++m_activeClients;
                m_activeLinks.push_back(link);
            }
            std::thread([this, clientLink = std::move(link)]() mutable {
                HandleClient(std::move(clientLink));
                std::lock_guard lock(m_clientMutex);
                if (--m_activeClients == 0) m_clientCv.notify_all();
            }).detach();
        }
    }
};

} // namespace PS::SaveSync
