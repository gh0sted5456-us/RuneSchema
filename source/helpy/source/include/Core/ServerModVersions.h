#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace PS::ServerModVersions {
enum class State {Match,Different,Missing,Disabled,Unknown,Ambiguous};
enum class Tone {Neutral,Aligned,Differences};
struct Result {State Status=State::Unknown;std::string Version;bool Excluded=false;};
struct Summary {
    bool Ready=false;size_t Matched=0,Different=0,Missing=0,Disabled=0,Ambiguous=0,Unversioned=0,ClientOnly=0,ClientOnlyEnabled=0;
    Tone Alignment()const{return !Ready?Tone::Neutral:Different||Missing||Disabled||Ambiguous?Tone::Differences:Matched?Tone::Aligned:Tone::Neutral;}
    bool operator==(const Summary&)const=default;
};
struct Report {Summary Counts;std::vector<Result> Host;std::vector<size_t> ClientOnly;};
inline std::string Fold(std::string value){for(auto& c:value)if(c>='A'&&c<='Z')c+=32;return value;}
inline std::string Version(std::string value){const auto first=value.find_first_not_of(" \t\r\n");return first==value.npos?std::string{}:value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);}
inline Report Build(const nlohmann::json& server,const nlohmann::json& installed,bool ready){
    using Index=std::map<std::string,std::vector<size_t>>;Index folders,identities;std::set<size_t> shared;
    if(ready)for(size_t i=0;i<installed.size();++i){const auto& row=installed[i];if(!row.value("Present",false))continue;
        folders[Fold(row.value("Name",std::string{}))].push_back(i);
        const auto id=row.value("Metadata",nlohmann::json::object()).value("modId",std::string{});
        if(!id.empty())identities[Fold(id)].push_back(i);
    }
    Report report;report.Counts.Ready=ready;report.Host.reserve(server.size());
    for(const auto& remote:server){Result match;const auto version=Version(remote.value("Version",std::string{}));match.Excluded=version.empty();
        if(ready){
            const auto id=Fold(remote.value("ModId",remote.value("Id",std::string{})));
            const auto canonical=identities.find(id),folder=folders.find(id);
            const auto* candidates=canonical!=identities.end()?&canonical->second:!remote.contains("ModId")&&folder!=folders.end()?&folder->second:nullptr;
            if(!candidates)match.Status=State::Missing;
            else{shared.insert(candidates->begin(),candidates->end());
                match.Excluded|=std::all_of(candidates->begin(),candidates->end(),[&](size_t i){return Version(installed[i].value("Metadata",nlohmann::json::object()).value("version",std::string{})).empty();});
                if(candidates->size()!=1)match.Status=State::Ambiguous;
                else{const auto& row=installed[candidates->front()];match.Version=Version(row.value("Metadata",nlohmann::json::object()).value("version",std::string{}));
                    match.Excluded|=match.Version.empty();
                    match.Status=!row.value("Enabled",false)?State::Disabled:match.Excluded?State::Unknown:match.Version==version?State::Match:State::Different;
                }
            }
            if(match.Excluded)++report.Counts.Unversioned;
            else switch(match.Status){case State::Match:++report.Counts.Matched;break;case State::Different:++report.Counts.Different;break;case State::Missing:++report.Counts.Missing;break;case State::Disabled:++report.Counts.Disabled;break;case State::Ambiguous:++report.Counts.Ambiguous;break;default:break;}
        }report.Host.push_back(std::move(match));
    }
    if(ready)for(size_t i=0;i<installed.size();++i)if(installed[i].value("Present",false)&&!shared.contains(i))report.ClientOnly.push_back(i);
    report.Counts.ClientOnly=report.ClientOnly.size();
    for(const auto i:report.ClientOnly)if(installed[i].value("Enabled",false))++report.Counts.ClientOnlyEnabled;
    return report;
}
inline std::vector<Result> Compare(const nlohmann::json& server,const nlohmann::json& installed,bool ready){return Build(server,installed,ready).Host;}
// How much a host/client difference matters in play. A mod that differs, is missing or is disabled here can give the
// two sides different content IDs: items turn into the wrong thing, or the game disconnects. Mods only this player
// has enabled don't exist for the host, so their content may not show for others or may not work there.
enum class Risk {None,ClientOnly,Mismatch};
inline size_t Problems(const Summary& s){return s.Different+s.Missing+s.Disabled+s.Ambiguous;}
inline Risk RiskOf(const Summary& s){return !s.Ready?Risk::None:Problems(s)?Risk::Mismatch:s.ClientOnlyEnabled?Risk::ClientOnly:Risk::None;}
inline std::string Headline(const Summary& s){
    if(!s.Ready)return "Comparing this world's mods with yours...";
    std::string parts;const auto add=[&](size_t n,const std::string& what){if(!n)return;if(!parts.empty())parts+=", ";parts+=std::to_string(n)+" "+what;};
    add(s.Different,"different version"+std::string(s.Different==1?"":"s"));add(s.Missing,"missing");add(s.Disabled,"disabled here");add(s.Ambiguous,s.Ambiguous==1?"installed twice":"installed twice");
    if(!parts.empty())return "This world's mods don't match yours: "+parts+".";
    if(s.ClientOnlyEnabled)return "You have "+std::to_string(s.ClientOnlyEnabled)+" enabled mod"+(s.ClientOnlyEnabled==1?"":"s")+" this world doesn't use.";
    return s.Matched?"Your mods match this world ("+std::to_string(s.Matched)+").":"This world reports no versioned RuneSchema mods.";
}
inline const char* Consequence(Risk risk){
    return risk==Risk::Mismatch?"RuneSchema aligns matching mods automatically so you can still join, but missing or different-version mods may have items or features that don't work as expected (and in rare cases could disconnect). Match the host's mods for the smoothest play."
        :risk==Risk::ClientOnly?"Extra client-only mods stay local while matching server mods still sync; client-only items or buildings won't work in this world.":"";
}
inline const char* Label(State state){switch(state){case State::Match:return "Match";case State::Different:return "Different";case State::Missing:return "Missing";case State::Disabled:return "Disabled";case State::Ambiguous:return "Copies";default:return "Unknown";}}
inline std::string Text(const nlohmann::json& server,const nlohmann::json& installed,const Report& report){
    const auto& n=report.Counts;std::string text="RuneSchema client / host mod report\n";
    if(!n.Ready)return text+"Installed client metadata is not ready.\n";
    text+="Matched: "+std::to_string(n.Matched)+" | Different: "+std::to_string(n.Different)+" | Missing: "+std::to_string(n.Missing)+" | Disabled: "+std::to_string(n.Disabled)+" | Multiple copies: "+std::to_string(n.Ambiguous)+"\nUnversioned host/shared entries excluded: "+std::to_string(n.Unversioned)+" | Client-only: "+std::to_string(n.ClientOnly)+"\nVersion labels only; registry compatibility is checked separately.\n\nHost mods\n";
    for(size_t i=0;i<server.size();++i){const auto& row=server[i];const auto& match=report.Host.at(i);const auto version=Version(row.value("Version",std::string{}));
        text+=row.value("Name",row.value("Id",std::string{}))+" ["+row.value("ModId",row.value("Id",std::string{}))+"] | Host: "+(version.empty()?"Unversioned":version)+" | Client: "+(match.Status==State::Missing?"Missing":match.Status==State::Ambiguous?"Multiple copies":match.Version.empty()?"Unversioned":match.Version)+" | "+Label(match.Status)+(match.Excluded?" | Unversioned - excluded":"")+"\n";}
    text+="\nClient-only mods (excluded from alignment)\n";
    for(const auto i:report.ClientOnly){const auto& row=installed.at(i);const auto metadata=row.value("Metadata",nlohmann::json::object());const auto version=Version(metadata.value("version",std::string{}));
        text+=metadata.value("name",row.value("Name",std::string{}))+" ["+metadata.value("modId",row.value("Name",std::string{}))+"] | "+(version.empty()?"Unversioned - excluded":version)+" | "+(row.value("Enabled",false)?"Enabled":"Disabled")+"\n";}
    return text;
}
}
