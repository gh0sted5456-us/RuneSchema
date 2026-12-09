#include "Core/GamePassDirectConnect.h"
#include "Runtime/NativeExecutableDiscovery.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
namespace D=PS::GamePassDirectConnectContract;
void Check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){try{
    Check(D::Enabled(true,false),"Game Pass PC must expose Direct Connect");
    Check(!D::Enabled(false,false)&&!D::Enabled(false,true)&&!D::Enabled(true,true),"Other stores and dedicated servers must stay unchanged");
    for(unsigned tab=0;tab<256;++tab)for(std::uintptr_t flags:{0u,0x40u,0x202u,0x246u,0xffffffffu}){
        const auto actual=D::Flags(flags,static_cast<std::uint8_t>(tab));
        Check(actual==(tab==3?flags&~std::uintptr_t(0x40):flags),"Only Direct-tab equality may change");
        Check((actual&~std::uintptr_t(0x40))==(flags&~std::uintptr_t(0x40)),"Unrelated CPU flags changed");
    }
    std::vector<std::uint8_t> body(D::WindowOffset+D::Window.size(),0xcc);
    std::copy(D::Window.begin(),D::Window.end(),body.begin()+D::WindowOffset);
    Check(D::Verify(body),"Known branch context refused");
    Check(!D::Verify(std::span(body).first(body.size()-1)),"Truncated branch context accepted");
    for(std::size_t i=D::WindowOffset;i<body.size();++i){body[i]^=1;Check(!D::Verify(body),"Modified online check or Direct-tab context accepted");body[i]^=1;}
    if(argc==2){
        std::ifstream input(argv[1],std::ios::binary);Check(bool(input),"Read-only game image missing");
        std::vector<std::uint8_t> image{std::istreambuf_iterator<char>(input),{}};
        auto* found=static_cast<std::uint8_t*>(PS::NativeExecutableDiscovery::ResolveImage(image.data(),D::Signature));
        Check(found&&found-image.data()==0x72f8a50,"Native SwitchToTab does not match inspected Game Pass build");
        const auto offset=std::size_t(found-image.data());Check(offset<=image.size()&&D::WindowOffset+D::Window.size()<=image.size()-offset,"Game body out of bounds");
        Check(D::Verify({found,D::WindowOffset+D::Window.size()}),"Native branch context differs from disassembly");
    }
    std::cout<<"PASS: lane gates, 1280 flag cases, changed/truncated branch contexts and optional native image\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
