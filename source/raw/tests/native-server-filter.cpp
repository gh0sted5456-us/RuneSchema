#include "Core/NativeServerFilterContract.h"
#include <cassert>
#include <iostream>
#include <vector>
using namespace PS::NativeServerFilterContract;
template<class F> void Refuses(F function) {bool refused=false;try{function();}catch(const std::exception&){refused=true;}assert(refused);}
int main() {
    assert(ResolveApplyAddress(0x30e25127,0x0c7fb000)==0x05958ff0);
    assert(ResolveApplyAddress(0x194c6c05,0x0c819000)==0x05961180);
    assert(ResolveApplyAddress(0xeee4a2f3,0x0c823000)==0x05962540);
    assert(ResolveApplyAddress(0xf69b3c98,0x0c816000)==0x05960340);
    Refuses([]{ResolveApplyAddress(0x30e25127,0x0c819000);});
    Refuses([]{ResolveApplyAddress(0x194c6c05,0x0c7fb000);});
    Refuses([]{ResolveApplyAddress(0xeee4a2f3,0x0c819000);});
    Refuses([]{ResolveApplyAddress(0x194c6c05,0x0c823000);});
    Refuses([]{ResolveApplyAddress(0x00a58497,0x0de46000);});
    Verify(ApplyCode);
    Refuses([]{Verify(std::span(ApplyCode).first(31));});
    auto changed=ApplyCode;changed[4]^=1;Refuses([&]{Verify(changed);});

    std::vector<unsigned char> text(512,0xCC);
    std::copy(ExtendedApplyCode.begin(),ExtendedApplyCode.end(),text.begin()+0x80);
    const std::array singleSection{ExecutableSection{0x1000,text}};
    assert(ResolveApplyAddressFromSections(singleSection,0x2000)==0x1080);

    auto duplicateText=text;
    std::copy(ExtendedApplyCode.begin(),ExtendedApplyCode.end(),duplicateText.begin()+0x140);
    const std::array dupSection{ExecutableSection{0x1000,duplicateText}};
    Refuses([&]{ResolveApplyAddressFromSections(dupSection,0x2000);});

    auto driftedOffset=text;
    driftedOffset[0x80+48]^=0x10; // Perturb +0xA8 filter offset guard
    const std::array driftedSection{ExecutableSection{0x1000,driftedOffset}};
    Refuses([&]{ResolveApplyAddressFromSections(driftedSection,0x2000);});

    std::cout<<"Native server filter build/signature guards passed\n";
}
