#pragma once
#include <cctype>
#include <string_view>

// Raw DataTable wildcard keys. "*" alone still means every row; any other key
// containing '*' or '?' is a case-insensitive glob over row names.
namespace PS::RowNameGlob {
inline bool IsPattern(std::string_view key){return key.find('*')!=key.npos;}
inline bool MatchesAll(std::string_view pattern){return !pattern.empty()&&pattern.find_first_not_of('*')==pattern.npos;}
inline bool Matches(std::string_view pattern,std::string_view name){
    const auto same=[](char a,char b){return std::tolower(static_cast<unsigned char>(a))==std::tolower(static_cast<unsigned char>(b));};
    size_t p=0,n=0,star=pattern.npos,resume=0;
    while(n<name.size()){
        if(p<pattern.size()&&pattern[p]=='*'){star=p++;resume=n;continue;}
        if(p<pattern.size()&&(pattern[p]=='?'||same(pattern[p],name[n]))){++p;++n;continue;}
        if(star==pattern.npos)return false;
        p=star+1;n=++resume; // Let the last '*' absorb one more character.
    }
    while(p<pattern.size()&&pattern[p]=='*')++p;
    return p==pattern.size();
}
}
