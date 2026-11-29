#pragma once
// Pure boot-time caches and lookups shared by the loaders. No Unreal
// dependency, so the lookup and invalidation rules are unit-tested
// (tests/loader-pass.cpp).
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include "nlohmann/json.hpp"

namespace DragonWilds::LoaderBootCache {
// The object name an Unreal object path ends with: "/Game/A/DT_X.DT_X" and
// "/Game/A/B.B:DT_X" give "DT_X". A short name is returned unchanged, and a
// package path without an object part gives its last segment. Used to reject
// tables by name before any path string is built.
template<class Char>
std::basic_string_view<Char> ObjectName(std::basic_string_view<Char> path) {
    if(path.empty()||path.front()!=Char('/'))return path;
    const Char objectSeparators[]={Char('.'),Char(':'),Char(0)};
    auto last=path.find_last_of(objectSeparators);
    if(last==std::basic_string_view<Char>::npos)last=path.find_last_of(Char('/'));
    return path.substr(last+1);
}
inline std::string_view ObjectName(const char* path){return ObjectName(std::string_view(path));}
inline std::wstring_view ObjectName(const wchar_t* path){return ObjectName(std::wstring_view(path));}

// Exact ItemData object paths a recipe body names in ItemsConsumed and
// ItemsCreated, read where the recipe loader applies them (under
// "Properties" when that is an object). PersistenceIDs and malformed rows are
// skipped: they are resolved, and rejected, when the recipe is applied.
template<class Visit> void ForEachRecipeItemPath(const nlohmann::json& body,Visit&& visit) {
    if(!body.is_object())return;
    const auto* properties=&body;
    if(const auto found=body.find("Properties");found!=body.end()&&found->is_object())properties=&*found;
    for(const char* field:{"ItemsConsumed","ItemsCreated"}) {
        const auto rows=properties->find(field);
        if(rows==properties->end()||!rows->is_array())continue;
        for(const auto& row:*rows) {
            if(!row.is_object())continue;
            const auto item=row.find("ItemData");
            if(item==row.end()||!item->is_string())continue;
            const auto& path=item->get_ref<const std::string&>();
            if(path.starts_with('/')&&path.find('.')!=std::string::npos)visit(path);
        }
    }
}

// Results memoised per key until Invalidate(). A scan that throws stores
// nothing, so the next Get scans again. A result computed while another
// thread invalidated the cache is returned but not kept.
template<class Key,class Value,class Hash=std::hash<Key>>
class Snapshot {
    std::unordered_map<Key,Value,Hash> m_values;
    std::uint64_t m_generation=0;
    std::size_t m_scans=0;
    mutable std::mutex m_mutex;
public:
    template<class Scan> Value Get(const Key& key,Scan&& scan) {
        std::uint64_t generation=0;
        {
            std::lock_guard lock(m_mutex);
            if(const auto found=m_values.find(key);found!=m_values.end())return found->second;
            generation=m_generation;
        }
        // Scan outside the lock: it may be slow, and it must not deadlock if
        // it reaches another cached lookup.
        Value value=std::forward<Scan>(scan)();
        std::lock_guard lock(m_mutex);
        ++m_scans;
        if(generation==m_generation)m_values.insert_or_assign(key,value);
        return value;
    }
    void Invalidate() {std::lock_guard lock(m_mutex);m_values.clear();++m_generation;}
    void Erase(const Key& key) {std::lock_guard lock(m_mutex);m_values.erase(key);}
    bool Contains(const Key& key) const {std::lock_guard lock(m_mutex);return m_values.contains(key);}
    std::size_t Size() const {std::lock_guard lock(m_mutex);return m_values.size();}
    std::size_t Scans() const {std::lock_guard lock(m_mutex);return m_scans;}
    std::uint64_t Generation() const {std::lock_guard lock(m_mutex);return m_generation;}
};
}
