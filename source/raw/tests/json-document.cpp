#include "Core/JsonDocument.h"
#include "nlohmann/json.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#endif

int main() {
    using namespace PS::JsonHelpers;
    namespace fs = std::filesystem;
    auto check=[](bool value){if(!value)throw std::runtime_error("JSON document contract failed");};
    auto rejects=[&](auto action){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}check(rejected);};
    nlohmann::json values={{"real",2.5},{"whole",7},{"text","rune"}};
    double real=0;int whole=0;std::string text;
    ParseDouble(values,"real",real);ParseInteger(values,"whole",whole);ParseString(values,"text",text);
    check(real==2.5 && whole==7 && text=="rune");
    rejects([&]{ParseInteger(values,"real",whole);});
    rejects([&]{ParseString(values,"whole",text);});
    rejects([&]{ValidateFieldExists(values,"missing");});
    check(FieldExists(values,"text") && !FieldExists(values,"missing"));
    const auto folder=fs::temp_directory_path()/("runeschema-json-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(folder);
    struct Cleanup {fs::path path;~Cleanup(){std::error_code error;fs::remove_all(path,error);}} cleanup{folder};
    std::ofstream(folder/"b.json")<<R"({"order":2})";
    std::ofstream(folder/"a.jsonc")<<"// comment\n{\"order\":1}";
    std::ofstream(folder/"ignored.txt")<<"invalid";
    fs::create_directory(folder/"nested");std::ofstream(folder/"nested"/"c.json")<<R"({"order":3})";
    std::vector<int> visited;
    ParseJsonFilesInPath(folder,[&](const auto& document){visited.push_back(document.at("order").template get<int>());});
    check(visited==std::vector<int>({1,2,3}));
    ParseJsonFileInPath(folder/"missing.json",[&](const auto&){throw std::runtime_error("Missing file visited");});
    std::ofstream(folder/"broken.json")<<"{";
    bool contextual=false;
    try{ParseJsonFilesInPath(folder,[](const auto&){});}catch(const std::exception& error){contextual=std::string(error.what()).find("broken.json")!=std::string::npos;}
    check(contextual);
    std::vector<int> isolated;std::vector<std::string> failures;
    ParseJsonFilesInPathIsolated(folder,
        [&](const auto& document){isolated.push_back(document.at("order").template get<int>());},
        [&](const auto& path,const auto& error){failures.push_back(path.filename().string()+":"+error);});
    check(isolated==std::vector<int>({1,2,3}) && failures.size()==1
        && failures[0].find("broken.json")!=std::string::npos);
    std::vector<std::string> sources;
    ParseJsonFilesInPathWithSourceIsolated(folder,
        [&](const auto& document,const auto& source){
            if(document.contains("order"))sources.push_back(source.generic_string());
        },[](const auto&,const auto&){});
    check(sources==std::vector<std::string>({"a.jsonc","b.json","nested/c.json"}));
    const auto batch=folder/"prefetch";
    fs::create_directory(batch);
    for(int index=10;index<22;++index)
        std::ofstream(batch/(std::to_string(index)+".json"))<<nlohmann::json{{"order",index}};
    const auto caller=std::this_thread::get_id();
    visited.clear();
    failures.clear();
    ParseJsonFilesInPathIsolated(batch,[&](const auto& document){
        check(std::this_thread::get_id()==caller);
        const auto order=document.at("order").template get<int>();
        if(order==14)throw std::runtime_error("fixture callback refused");
        visited.push_back(order);
    },[&](const auto& path,const auto&){
        check(std::this_thread::get_id()==caller);
        failures.push_back(path.filename().string());
    });
    check(visited==std::vector<int>({10,11,12,13,15,16,17,18,19,20,21}));
    check(failures==std::vector<std::string>({"14.json"}));
    // One unparseable file must not skip the rest of its section: the good files load, then one summary names the bad one.
    const auto section=folder/"section";
    fs::create_directory(section);
    std::ofstream(section/"1-good.json")<<R"({"order":1})";
    std::ofstream(section/"2-broken.json")<<"{\"order\":";
    std::ofstream(section/"3-good.json")<<R"({"order":3})";
    std::ofstream(section/"4-good.json")<<R"({"order":4})";
    visited.clear();int throws=0;std::string summary;
    try{ParseJsonFilesInPathWithSource(section,[&](const auto& document,const auto&){visited.push_back(document.at("order").template get<int>());});}
    catch(const std::exception& error){++throws;summary=error.what();}
    check(visited==std::vector<int>({1,3,4}) && throws==1);
    check(summary.find("1 of 4 files failed")!=std::string::npos && summary.find("2-broken.json")!=std::string::npos && summary.size()<=600);
    // Callback failures are collected the same way.
    visited.clear();throws=0;
    try{ParseJsonFilesInPath(batch,[&](const auto& document){
        const auto order=document.at("order").template get<int>();
        if(order==14||order==17)throw std::runtime_error("fixture callback refused");
        visited.push_back(order);
    });}catch(const std::exception& error){++throws;summary=error.what();}
    check(visited==std::vector<int>({10,11,12,13,15,16,18,19,20,21}) && throws==1);
    check(summary.find("2 of 12 files failed: 14.json")!=std::string::npos && summary.find("17.json")!=std::string::npos);
    // Extensions match case-insensitively; macOS "._" sidecars, dotfiles and Office "~$" locks are never definitions.
    const auto junk=folder/"junk";
    fs::create_directory(junk);
    std::ofstream(junk/"Foo.JSON")<<R"({"order":1})";
    std::ofstream(junk/"Bar.JsonC")<<R"({"order":2})";
    std::ofstream(junk/"._x.json")<<"\x05\x16\x07 resource fork";
    std::ofstream(junk/"~$y.json")<<"locked";
    std::ofstream(junk/".hidden.json")<<"{";
#ifdef _WIN32
    std::ofstream(junk/"hidden.json")<<"{";
    check(SetFileAttributesW((junk/"hidden.json").c_str(),FILE_ATTRIBUTE_HIDDEN));
#endif
    sources.clear();
    ParseJsonFilesInPathWithSource(junk,[&](const auto&,const auto& source){sources.push_back(source.generic_string());});
    check(sources==std::vector<std::string>({"Bar.JsonC","Foo.JSON"}));
    check(IsJsonDefinition("a/Foo.JSON") && IsJsonDefinition("b.jsonc") && !IsJsonDefinition("c.json.bak") && !IsJsonDefinition("json"));
    check(IsIgnoredDefinitionName("a/._x.json") && IsIgnoredDefinitionName("~$y.json") && !IsIgnoredDefinitionName("a/x~$.json"));
    visited.clear();
    ParseJsonFileInPath(junk/"Foo.JSON",[&](const auto& document){visited.push_back(document.at("order").template get<int>());});
    check(visited==std::vector<int>({1}));
    std::cout<<"JSON document contracts passed\n";
}
