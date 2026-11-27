#include "Core/UE4SSBuildIdentity.h"
#include <cassert>
#include <fstream>
#include <iterator>
using namespace PS::UE4SSBuildIdentity;
int main(int argc,char** argv){
    const auto current=ParseStartup("[2026-11-27 09:16:13.1640908] UE4SS - v4.0.0 - Git SHA #30afe5f\r\n");
    assert(current&&current->Version=="4.0.0"&&current->Commit=="30afe5f");
    const auto previous=ParseStartup("[2026-10-16 09:16:13.1640908] UE4SS - v3.0.1 Beta #0 - Git SHA #f6d5f942\r\n");
    assert(previous&&previous->Version=="3.0.1 Beta #0"&&previous->Commit=="f6d5f942");
    const auto future=ParseStartup("UE4SS - v99.12.45 PreRelease #9999 - Git SHA #ABCDEF0123456789\n");
    assert(future&&future->Commit=="abcdef0123456789"); // identity is not a version gate
    constexpr auto pin="30afe5fff94a94c2313e220b2002059a080da9a0";
    const auto shortPin=ParseStartup("UE4SS - v4.0.0 - Git SHA #30afe5ff");
    assert(shortPin&&Compare(*shortPin,pin,"4.0.0")==Relation::Pinned);
    assert(Compare(*current,pin,"4.0.0")==Relation::Pinned);
    assert(Compare(*future,pin,"4.0.0")==Relation::Newer);
    assert(Compare(*previous,pin,"4.0.0")==Relation::Older);
    assert(Compare({"3.0.1","d935b5b"},pin,"4.0.0")==Relation::Older);
    assert(Compare({"3.0.1 Beta #0","1ba38db4"},pin,"4.0.0")==Relation::Older);
    assert(Compare({"4.0.1","1234567"},pin,"4.0.0")==Relation::Newer);
    assert(Compare({"4.0.0","1234567"},pin,"4.0.0")==Relation::Unknown);
    assert(!ParseStartup("UE4SS - vlatest - Git SHA #30afe5f"));
    assert(!ParseStartup("UE4SS - v4.0.0 - Git SHA #unknown"));
    assert(!ParseStartup("a log without a startup banner"));
    assert(!ParseStartup(std::string(16385,'x')));
    assert(argc==2);std::ifstream file(argv[1]);const std::string source{std::istreambuf_iterator<char>(file),{}};
    assert(source.find("LoadedContainsCommit")!=source.npos&&source.find("CompareFileTime")!=source.npos);
    assert(source.find("MatchesTarget")==source.npos&&source.find("no build-number ceiling")!=source.npos);
}
