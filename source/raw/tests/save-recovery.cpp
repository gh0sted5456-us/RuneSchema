#include "Core/SavePruneBackup.h"
#include <windows.h>
#include <iostream>
#include <stdexcept>
#undef assert
#define assert(value) ((value)?static_cast<void>(0):throw std::runtime_error(#value))
int main()try{
    namespace B=PS::SavePruneBackup;using J=nlohmann::json;
    const std::string guid="1234567890ABCDEF1234567890ABCDEF";
    const J native={{"meta_data",{{"char_guid",guid}}},{"GameProgress",{{"Inventory",{{"1",{{"ItemData","NativeItem1"},{"Count",3}}}}}}}};
    const auto directory=std::filesystem::temp_directory_path()/("save-recovery-"+std::to_string(GetCurrentProcessId()));
    const auto bytes=native.dump();const auto backups=directory/"whole-save-backups";
    const auto copy=B::Write(backups,bytes,guid);assert(PS::CacheBundleIO::Read(copy,B::MaximumBytes)==bytes);
    assert(B::Write(backups,bytes,guid)==copy);
    const auto provider=directory/"native-character.json";PS::CacheBundleIO::Publish(provider,bytes);
    assert(B::Provider(backups,{provider},guid)==1&&PS::CacheBundleIO::Read(provider,B::MaximumBytes)==bytes);
    std::string utf16="\xff\xfe";for(unsigned char c:bytes){utf16+=char(c);utf16+='\0';}
    assert(B::Decode(utf16)==native&&PS::CacheBundleIO::Read(B::Write(backups,utf16,guid),B::MaximumBytes)==utf16);
    bool rejected=false;try{B::Write(backups,bytes,"ABCDEF1234567890ABCDEF1234567890");}catch(...){rejected=true;}assert(rejected);
    PS::CacheBundleIO::Publish(copy,"corrupt existing backup");rejected=false;try{B::Write(backups,bytes,guid);}catch(...){rejected=true;}
    assert(rejected&&PS::CacheBundleIO::Read(provider,B::MaximumBytes)==bytes);
    rejected=false;try{B::Provider(backups,{},guid);}catch(...){rejected=true;}assert(rejected);
    std::filesystem::remove_all(PS::CacheBundleIO::NativePath(directory));
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
