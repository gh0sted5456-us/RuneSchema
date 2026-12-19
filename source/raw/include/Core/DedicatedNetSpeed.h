#pragma once
#include <algorithm>
#include <cstdint>

namespace PS { namespace Network { namespace DedicatedRate {
constexpr int32_t Stock=100000;
constexpr int32_t Maximum=1000000;

// Only replace the observed stock handshake. Never slow a faster link or
// raise a custom lower rate. Only stock driver limits can be superseded.
constexpr bool Enabled(int32_t configured) noexcept {
    return configured>Stock && configured<=Maximum;
}

constexpr int32_t Target(int32_t configured,int32_t current,int32_t driver,int32_t internet) noexcept {
    if(current!=Stock || !Enabled(configured) ||
       driver<Stock || internet<Stock)return current;
    if(driver!=Stock)configured=(std::min)(configured,driver);
    if(internet!=Stock)configured=(std::min)(configured,internet);
    return configured;
}

// The caller supplies only properties from a validated server connection.
// Repeat observations are idempotent. Verify a write before reporting it.
enum class Result { Unchanged, Applied, ReadbackFailed };
struct Rates { int32_t first,second; };

constexpr Rates ClientDefaults(int32_t configured,Rates player) noexcept {
    // Internet and LAN can be configured independently.
    if(!Enabled(configured))return player;
    return {player.first==Stock?configured:player.first,
            player.second==Stock?configured:player.second};
}

constexpr Rates DriverLimits(int32_t configured,Rates driver) noexcept {
    // Listen() may already have reduced MaxClientRate to MaxInternetClientRate.
    const auto ceiling=Target(configured,Stock,driver.first,driver.second);
    return {driver.first==Stock?ceiling:driver.first,
            driver.second==Stock?ceiling:driver.second};
}

constexpr bool Same(Rates a,Rates b) noexcept {
    return a.first==b.first && a.second==b.second;
}

constexpr Rates Restore(Rates before,Rates applied,Rates current) noexcept {
    return {current.first==applied.first?before.first:current.first,
            current.second==applied.second?before.second:current.second};
}

template<class Read,class Write>
inline Result ApplyPair(Rates before,Rates target,Read read,Write write) {
    if(Same(before,target))return Result::Unchanged;
    write(before,target);
    const auto actual=read();
    if(Same(actual,target))return Result::Applied;
    write(actual,Restore(before,target,actual));
    return Result::ReadbackFailed;
}

// ClientCapBandwidth has already run. SetNetSpeed can clamp both UPlayers
// to a stock client driver limit even after the server negotiated more.
// Never raise a deliberately slower rate or replace a higher custom setting.
struct ClientLink { int32_t driver,player,connection; };

constexpr ClientLink ClientTarget(int32_t configured,int32_t cap,ClientLink before) noexcept {
    if(!Enabled(configured) || cap<=Stock || before.driver<Stock ||
       before.player<Stock || before.connection<Stock ||
       (before.player!=Stock && before.connection!=Stock))return before;
    auto rate=(std::min)(configured,cap);
    if(before.driver!=Stock)rate=(std::min)(rate,before.driver);
    if(before.player!=Stock)rate=(std::min)(rate,before.player);
    if(before.connection!=Stock)rate=(std::min)(rate,before.connection);
    return {before.driver==Stock?rate:before.driver,
            before.player==Stock?rate:before.player,
            before.connection==Stock?rate:before.connection};
}

constexpr bool SameLink(ClientLink a,ClientLink b) noexcept {
    return a.driver==b.driver && a.player==b.player && a.connection==b.connection;
}

template<class Read,class Write>
inline Result ApplyClient(int32_t configured,int32_t cap,ClientLink before,Read read,Write write) {
    const auto target=ClientTarget(configured,cap,before);
    if(SameLink(target,before))return Result::Unchanged;
    write(before,target);
    const auto actual=read();
    if(SameLink(target,actual))return Result::Applied;
    const auto live=Restore({before.player,before.connection},
                            {target.player,target.connection},{actual.player,actual.connection});
    write(actual,ClientLink{actual.driver==target.driver?before.driver:actual.driver,live.first,live.second});
    return Result::ReadbackFailed;
}

template<class Read,class Write>
inline Result Apply(int32_t configured,int32_t driver,int32_t internet,Read read,Write write) {
    const auto before=read();
    const auto after=Target(configured,before,driver,internet);
    if(after==before)return Result::Unchanged;
    write(after);
    if(read()==after)return Result::Applied;
    write(before);
    return Result::ReadbackFailed;
}
}}}
