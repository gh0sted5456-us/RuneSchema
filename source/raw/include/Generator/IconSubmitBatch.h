#pragma once
#include "Generator/ToolRequest.h"
#include <cstddef>
#include <string>

namespace PS::IconSubmitBatch {
// Most icons one IconSubmit call may carry. Entries past it are rejected with
// Retry so the sender re-queues them; the game mailbox cap still applies per icon.
inline constexpr std::size_t MaxIcons=32;
inline constexpr std::size_t MaxIconBytes=4096;
// Single form {Icon:"..."} replies {Accepted:bool} exactly as before.
// Batch form {Icons:[{Icon:"..."}|"...",...]} replies
// {Accepted:<all accepted>,AcceptedCount:n,Results:[{Accepted,Retry},...]}, one per entry in
// request order. Icons are not echoed so the reply stays far below the 4096-byte reply buffer.
// Retry=true means the mailbox (or batch limit) was full: send that icon again later.
// Retry=false with Accepted=false means the entry itself is invalid.
inline nlohmann::json Reply(const nlohmann::json& request) {
    const auto valid=[](const std::string& icon){return !icon.empty()&&icon.size()<=MaxIconBytes;};
    if(!request.contains("Icons")) {
        const auto icon=request.value("Icon",std::string{});
        return {{"Accepted",valid(icon)&&ItemIconRequests::TrySubmit(nlohmann::json{{"Icon",icon}})}};
    }
    auto results=nlohmann::json::array();std::size_t accepted=0;bool full=false;
    const auto& icons=request.at("Icons");
    if(icons.is_array())for(const auto& entry:icons) {
        std::string icon;
        if(entry.is_string())icon=entry.get<std::string>();
        else if(entry.is_object()&&entry.contains("Icon")&&entry["Icon"].is_string())icon=entry["Icon"].get<std::string>();
        bool ok=false,retry=false;
        if(!valid(icon)){}
        // Once the mailbox refuses one icon, the rest of this batch would be
        // refused too; skip the lock and report them all as retry.
        else if(full||results.size()>=MaxIcons)retry=true;
        else if(ItemIconRequests::TrySubmit(nlohmann::json{{"Icon",icon}})){ok=true;++accepted;}
        else retry=full=true;
        results.push_back({{"Accepted",ok},{"Retry",retry}});
    }
    return {{"Accepted",!results.empty()&&accepted==results.size()},{"AcceptedCount",accepted},{"Results",std::move(results)}};
}
}
