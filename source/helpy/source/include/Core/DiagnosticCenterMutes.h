#pragma once
#include "Core/DiagnosticCenterModel.h"
#include "Core/DiagnosticCenterHistory.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace PS::DiagnosticCenterMutes {
enum class Scope { Exact, Category, Code, Prefix };
enum class Duration { Session, Persistent };
struct Rule {
    Scope Kind=Scope::Exact;
    Duration Lifetime=Duration::Session;
    LiveLog::Level Severity=LiveLog::Level::Warning;
    std::string Match;
    std::uint64_t Suppressed=0;
    // Human-readable name saved alongside the matching identity.
    std::string Label;
    // When true, matching groups are also silenced/hidden in Diagnostics lists
    // and counts (not just toast pop-ups). Original logs are never modified.
    bool HideInDiagnostics=false;
};
inline constexpr const char* IconResolverPrefix="Helpy icon resolver:";
inline constexpr const char* PathResolverPrefix="[DEGRADED][RESOLVER:path]";
inline constexpr const char* DeliveryResolverCode="RS-ITEM-002";

inline const char* Name(Scope value){
    switch(value){
        case Scope::Exact:return "Specific issue";
        case Scope::Category:return "Category";
        case Scope::Code:return "Diagnostic code";
        case Scope::Prefix:return "Message family";
    }
    return "Specific issue";
}
inline const char* Name(Duration value){return value==Duration::Session?"This session":"Until unmuted";}
inline const char* ScopeToken(Scope value){
    switch(value){
        case Scope::Exact:return "exact";
        case Scope::Category:return "category";
        case Scope::Code:return "code";
        case Scope::Prefix:return "prefix";
    }
    return "exact";
}
inline std::optional<Scope> ParseScope(std::string_view token){
    if(token=="exact")return Scope::Exact;
    if(token=="category")return Scope::Category;
    if(token=="code")return Scope::Code;
    if(token=="prefix")return Scope::Prefix;
    return std::nullopt;
}
inline std::string FamilyPrefixOf(std::string_view text){
    while(!text.empty()&&(text.front()==' '||text.front()=='\t'))text.remove_prefix(1);
    if(text.empty())return {};
    static constexpr std::array<const char*,4> known{
        IconResolverPrefix,
        PathResolverPrefix,
        "[REGISTRY][ITEM][UNRESOLVED-RUNESCHEMA]",
        "Item Delivery |"
    };
    for(const char* prefix:known){
        if(text.find(prefix)!=std::string_view::npos)return std::string(prefix);
    }
    const std::size_t limit=std::min<std::size_t>(text.size(),48);
    for(std::size_t i=0;i<limit;++i){
        const char ch=text[i];
        if(ch=='\''||ch=='"'||ch=='='||ch=='/'||ch=='\\'||ch=='\n'||ch=='\r')break;
        if(ch==':'){
            if(i>=4)return std::string(text.substr(0,i+1));
            break;
        }
    }
    return {};
}
inline std::string FamilyPrefixOf(const DiagnosticCenterModel::Group& group){
    if(auto p=FamilyPrefixOf(group.Message);!p.empty())return p;
    return FamilyPrefixOf(group.Title);
}
inline bool MatchesRule(const Rule& rule,LiveLog::Level severity,std::string_view identity,
                        std::string_view category,std::string_view code,std::string_view message){
    if(rule.Severity!=severity)return false;
    switch(rule.Kind){
        case Scope::Exact:return rule.Match==identity;
        case Scope::Category:return rule.Match==category;
        case Scope::Code:return !code.empty()&&rule.Match==code;
        case Scope::Prefix:return !rule.Match.empty()&&message.find(rule.Match)!=std::string_view::npos;
    }
    return false;
}
class Manager {
    std::filesystem::path m_file;
    std::vector<Rule> m_rules;
    std::string m_error;
    std::uint64_t m_revision=0;
public:
    void Open(const std::filesystem::path& parent){
        m_file=parent/"diagnostic-mutes.json";m_rules.clear();m_error.clear();++m_revision;
        try{
            std::error_code ec;if(!std::filesystem::is_regular_file(m_file,ec))return;
            if(std::filesystem::file_size(m_file,ec)>1024*1024||ec)throw std::runtime_error("Mute file exceeds safety limit");
            std::ifstream in(m_file,std::ios::binary);if(!in)return;
            const auto doc=nlohmann::json::parse(in);
            if(doc.value("version",0)!=1||!doc.contains("rules")||!doc["rules"].is_array())return;
            for(const auto& item:doc["rules"]){
                if(!item.is_object()||m_rules.size()>=256)break;
                const auto match=item.value("match",std::string{});
                const auto severity=item.value("severity",-1);
                const auto scope=ParseScope(item.value("scope",std::string{}));
                if(match.empty()||match.size()>32768||severity<0||severity>3||!scope)continue;
                auto label=item.value("label",std::string{});
                if(label.size()>240)label.resize(240);
                if(label.empty())label=*scope==Scope::Exact?"Specific issue (saved before labels)":match;
                const bool hide=item.value("hideInDiagnostics",false);
                m_rules.push_back({*scope,Duration::Persistent,static_cast<LiveLog::Level>(severity),match,0,label,hide});
            }
        }catch(const std::exception& e){m_error=e.what();}
    }
    void ResetSession(){
        const auto before=m_rules.size();
        std::erase_if(m_rules,[](const Rule& rule){return rule.Lifetime==Duration::Session;});
        for(auto& rule:m_rules)rule.Suppressed=0;
        if(m_rules.size()!=before)++m_revision;
    }
    const std::vector<Rule>& Rules()const{return m_rules;}
    const std::string& Error()const{return m_error;}
    std::uint64_t Revision()const{return m_revision;}
    bool AddRaw(Scope kind,Duration duration,LiveLog::Level severity,std::string match,std::string label,bool hideInDiagnostics=false){
        if(match.empty()||match.size()>32768)return false;
        if(label.empty())label=match;
        if(label.size()>240)label.resize(240);
        for(auto& rule:m_rules){
            if(rule.Kind==kind&&rule.Lifetime==duration&&rule.Severity==severity&&rule.Match==match){
                if(!rule.HideInDiagnostics&&hideInDiagnostics){
                    rule.HideInDiagnostics=true;
                    ++m_revision;
                    if(duration==Duration::Persistent)Save();
                    return true;
                }
                return false;
            }
        }
        if(m_rules.size()>=256)return false;
        m_rules.push_back({kind,duration,severity,std::move(match),0,std::move(label),hideInDiagnostics});
        ++m_revision;
        if(duration==Duration::Persistent)Save();
        return true;
    }
    bool Add(const DiagnosticCenterModel::Group& group,Scope kind,Duration duration,bool hideInDiagnostics=false){
        std::string match,label;
        switch(kind){
            case Scope::Exact:match=group.Key;label=group.Title;break;
            case Scope::Category:match=group.Category;label=group.Category;break;
            case Scope::Code:match=group.Code;label=group.Code;break;
            case Scope::Prefix:match=FamilyPrefixOf(group);label=match;break;
        }
        return AddRaw(kind,duration,group.Severity,std::move(match),std::move(label),hideInDiagnostics);
    }
    bool IsSilenced(const DiagnosticCenterModel::Group& group)const{
        const std::string_view message=group.Message.empty()?std::string_view(group.Title):std::string_view(group.Message);
        for(const auto& rule:m_rules){
            if(!rule.HideInDiagnostics)continue;
            if(MatchesRule(rule,group.Severity,group.Key,group.Category,group.Code,message))return true;
        }
        return false;
    }
    std::optional<std::size_t> FindSilencedRule(const DiagnosticCenterModel::Group& group)const{
        const std::string_view message=group.Message.empty()?std::string_view(group.Title):std::string_view(group.Message);
        for(std::size_t i=0;i<m_rules.size();++i){
            if(!m_rules[i].HideInDiagnostics)continue;
            if(MatchesRule(m_rules[i],group.Severity,group.Key,group.Category,group.Code,message))return i;
        }
        return std::nullopt;
    }
    bool HasRule(Scope kind,LiveLog::Level severity,std::string_view match,bool silencedOnly=true)const{
        for(const auto& rule:m_rules){
            if(silencedOnly&&!rule.HideInDiagnostics)continue;
            if(rule.Kind==kind&&rule.Severity==severity&&rule.Match==match)return true;
        }
        return false;
    }
    bool RemoveMatching(Scope kind,LiveLog::Level severity,std::string_view match,bool silencedOnly=true){
        bool removed=false,persist=false;
        for(auto it=m_rules.begin();it!=m_rules.end();){
            if((!silencedOnly||it->HideInDiagnostics)&&it->Kind==kind&&it->Severity==severity&&it->Match==match){
                persist=persist||it->Lifetime==Duration::Persistent;
                it=m_rules.erase(it);removed=true;
            }else ++it;
        }
        if(removed){++m_revision;if(persist)Save();}
        return removed;
    }
    bool SilenceItemResolverActive()const{
        return HasRule(Scope::Prefix,LiveLog::Level::Warning,IconResolverPrefix,true);
    }
    void SetSilenceItemResolver(bool enabled){
        if(enabled){
            AddRaw(Scope::Prefix,Duration::Persistent,LiveLog::Level::Warning,IconResolverPrefix,"Failed item icon resolver warnings",true);
            AddRaw(Scope::Prefix,Duration::Persistent,LiveLog::Level::Warning,PathResolverPrefix,"Failed UE4SS object-path resolver warnings",true);
            AddRaw(Scope::Code,Duration::Persistent,LiveLog::Level::Warning,DeliveryResolverCode,"RS-ITEM-002: Delivery item resolver unavailable",true);
        }else{
            RemoveMatching(Scope::Prefix,LiveLog::Level::Warning,IconResolverPrefix,true);
            RemoveMatching(Scope::Prefix,LiveLog::Level::Warning,PathResolverPrefix,true);
            RemoveMatching(Scope::Code,LiveLog::Level::Warning,DeliveryResolverCode,true);
        }
    }
    bool Suppress(const LiveLog::Entry& entry){
        const auto identity=DiagnosticCenterModel::IdentityOf(entry);
        const auto category=DiagnosticCenterModel::CategoryOf(entry);
        const std::string_view message=entry.Message.empty()?std::string_view(entry.Text):std::string_view(entry.Message);
        bool suppressed=false;
        for(auto& rule:m_rules){
            if(MatchesRule(rule,entry.Severity,identity,category,entry.ReportedCode,message)){
                ++rule.Suppressed;suppressed=true;
            }
        }
        return suppressed;
    }
    bool SuppressStructured(const DiagnosticCenterModel::Group& group){
        const std::string_view message=group.Message.empty()?std::string_view(group.Title):std::string_view(group.Message);
        bool suppressed=false;
        for(auto& rule:m_rules){
            if(MatchesRule(rule,group.Severity,group.Key,group.Category,group.Code,message)){
                ++rule.Suppressed;suppressed=true;
            }
        }
        return suppressed;
    }
    bool Remove(std::size_t index){
        if(index>=m_rules.size())return false;
        const bool persist=m_rules[index].Lifetime==Duration::Persistent;
        m_rules.erase(m_rules.begin()+static_cast<std::ptrdiff_t>(index));
        ++m_revision;
        if(persist)Save();
        return true;
    }
    void ClearSilenced(){
        bool removed=false,persist=false;
        for(auto it=m_rules.begin();it!=m_rules.end();){
            if(it->HideInDiagnostics){persist=persist||it->Lifetime==Duration::Persistent;it=m_rules.erase(it);removed=true;}
            else ++it;
        }
        if(removed){++m_revision;if(persist)Save();}
    }
    void Save(){
        if(m_file.empty())return;
        nlohmann::json doc={{"version",1},{"rules",nlohmann::json::array()}};
        for(const auto& rule:m_rules)if(rule.Lifetime==Duration::Persistent){
            nlohmann::json row={{"scope",ScopeToken(rule.Kind)},
                {"severity",static_cast<int>(rule.Severity)},{"match",rule.Match},{"label",rule.Label}};
            if(rule.HideInDiagnostics)row["hideInDiagnostics"]=true;
            doc["rules"].push_back(std::move(row));
        }
        if(!DiagnosticCenterHistory::AtomicReplace(m_file,doc.dump(2)))m_error="Failed to persist notification mute rules";
        else m_error.clear();
    }
};
}
