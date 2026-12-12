#include <stdexcept>
#include <string>
#include "Runtime/RegistryManifestSummary.h"

int main()
{
    using namespace PS::RegistryManifestSummary;
    const std::string local=R"({"entries":[{"owner":"Bard","key":"Bard:note"},{"owner":"Flintlock","key":"Flintlock:shot"}]})";
    const std::string authority=R"({"entries":[{"owner":"Bard","key":"Bard:note2"},{"owner":"Summoning","key":"Summoning:cast"}]})";
    const auto difference=Difference(Owners(local),Owners(authority));
    if(difference.find("different=Bard")==std::string::npos
        || difference.find("client-only=Flintlock")==std::string::npos
        || difference.find("authority-only=Summoning")==std::string::npos)
        throw std::runtime_error("Registry manifest difference did not identify the affected mods");

    const auto session=Negotiate(Owners(local),Owners(authority));
    if(session.Exact() || session.Matched.size()!=0 || session.Different.size()!=1
        || session.ClientOnly.size()!=1 || session.AuthorityOnly.size()!=1
        || session.Summary()!="matched=0, changed=1, client-extras=1, unavailable-locally=1")
        throw std::runtime_error("Permissive session negotiation did not classify the manifests");

    const auto exact=Negotiate(Owners(local),Owners(local));
    if(!exact.Exact() || exact.Matched.size()!=2)
        throw std::runtime_error("Exact session negotiation was not accepted");
    const Fingerprints lanes{{"items","id-ordered-fingerprint"}};
    const auto check=[](bool value){if(!value)throw std::runtime_error("Registry parity verification failed");};
    check(Compatibility(exact,exact,true,true,lanes,lanes)=="verified");
    check(Compatibility(session,exact,true,true,lanes,lanes)=="different");
    check(Compatibility(exact,session,true,true,lanes,lanes)=="different");
    check(Compatibility(exact,exact,true,true,lanes,{{"items","different-order"}})=="different");
    check(Compatibility(exact,exact,true,false,{},lanes)=="unverified");
    check(Compatibility(exact,exact,false,true,lanes,lanes)=="unverified");
    const auto extras=Negotiate({{"shared","same"},{"local-ui","extra"}},{{"shared","same"}});
    check(!extras.Exact()&&extras.SharedMatch());
    check(Compatibility(extras,exact,true,true,lanes,lanes)=="verified");
    check(Compatibility(extras,exact,true,true,{{"items","includes-client-extras"}},lanes,true)=="verified");
    check(Compatibility(extras,exact,true,true,{{"items","includes-client-extras"}},lanes,false)=="different");
    check(Compatibility(session,exact,true,true,lanes,lanes,true)=="different");
    auto baseline=nlohmann::json::parse(local);baseline["counts"]={{"entries",2},{"modEntries",2}};
    auto profiles=baseline;profiles["entries"].push_back({{"owner","Bard"},{"key","Bard:profile"},{"kind","LocalProfile"},{"profile",{{"Class","/Game/Bard/BPC_Profile.BPC_Profile_C"}}}});
    profiles["counts"]["entries"]=3;profiles["counts"]["modEntries"]=3;
    check(Owners(profiles.dump())==Owners(baseline.dump()));
    check(NetworkSnapshot(profiles.dump())==baseline.dump());
    check(NetworkSnapshot(local)==local);
    for(const auto& bytes:{local,authority,profiles.dump(),std::string{}}) {
        NetworkPrefix cached(bytes);
        for(const auto* ids:{"","lanes-a","lanes-b"})
            check(cached.Finish(ids)=="fnv1a64:"+Fingerprint(NetworkSnapshot(bytes)+"\nnetwork-identities="+ids));
        if(!bytes.empty())check(ParsedOwners(nlohmann::json::parse(bytes))==Owners(bytes));
    }
}
