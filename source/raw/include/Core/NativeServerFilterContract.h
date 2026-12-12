#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace PS::NativeServerFilterContract {
struct Build { std::uint32_t Stamp, ImageSize, ApplyAddress; };
inline constexpr std::array Builds{
    Build{0x30e25127, 0x0c7fb000, 0x05958ff0}, // CL-254097
    Build{0x194c6c05, 0x0c819000, 0x05961180}, // CL-258140
    Build{0xeee4a2f3, 0x0c823000, 0x05962540}, // CL-260223
    Build{0xf69b3c98, 0x0c816000, 0x05960340}, // CL-261625
};
inline constexpr std::array<unsigned char,32> ApplyCode{
    0x40,0x55,0x56,0x41,0x55,0x48,0x8d,0x6c,0x24,0xb9,0x48,0x81,0xec,0xa0,0x00,0x00,
    0x00,0x48,0x8b,0xf1,0x4d,0x85,0xc0,0x0f,0x84,0x37,0x02,0x00,0x00,0x41,0x8b,0x40};
// Relocation-free 87-byte prefix covering frame setup, UWorld ObjectFlags (+0x08),
// UDominionAccessibilitySettings filter guard (+0xA8), and UWorld::OwningGameInstance (+0x228),
// verified byte-identical across CL-261625 Dedicated Server and Luminance CL-267676.
inline constexpr auto ExtendedApplyCode=std::to_array<unsigned char>({
    0x40,0x55,0x56,0x41,0x55,0x48,0x8d,0x6c,0x24,0xb9,0x48,0x81,0xec,0xa0,0x00,0x00,
    0x00,0x48,0x8b,0xf1,0x4d,0x85,0xc0,0x0f,0x84,0x37,0x02,0x00,0x00,0x41,0x8b,0x40,
    0x08,0xc1,0xe8,0x1e,0xf6,0xd0,0xa8,0x01,0x0f,0x84,0x26,0x02,0x00,0x00,0x80,0xb9,
    0xa8,0x00,0x00,0x00,0x00,0x75,0x08,0x84,0xd2,0x0f,0x84,0x15,0x02,0x00,0x00,0xc6,
    0x81,0xa8,0x00,0x00,0x00,0x00,0x49,0x8b,0x88,0x28,0x02,0x00,0x00,0x48,0x85,0xc9,
    0x0f,0x84,0x42,0x02,0x00,0x00,0xe8});
static_assert(ExtendedApplyCode.size()==87&&ExtendedApplyCode.back()==0xe8);
struct ExecutableSection {
    std::uint32_t VirtualAddress{};
    std::span<const unsigned char> Bytes{};
};
inline std::uint32_t ResolveApplyAddress(std::uint32_t stamp,std::uint32_t size) {
    for(const auto& build:Builds)
        if(stamp==build.Stamp && size==build.ImageSize)return build.ApplyAddress;
    throw std::runtime_error("This dedicated-server build's native filter setup has not been verified");
}
inline std::uint32_t ResolveApplyAddressFromSections(std::span<const ExecutableSection> sections,std::uint32_t imageSize) {
    std::uint32_t foundAddress=0;
    std::size_t matches=0;
    for(const auto& section:sections) {
        if(section.Bytes.size()<ExtendedApplyCode.size())continue;
        auto it=section.Bytes.begin();
        while(true) {
            it=std::search(it,section.Bytes.end(),ExtendedApplyCode.begin(),ExtendedApplyCode.end());
            if(it==section.Bytes.end())break;
            const auto offset=static_cast<std::size_t>(std::distance(section.Bytes.begin(),it));
            if(offset>imageSize || section.VirtualAddress>imageSize-offset)
                throw std::runtime_error("Resolved native server filter address exceeds image bounds");
            foundAddress=section.VirtualAddress+static_cast<std::uint32_t>(offset);
            if(++matches>1)
                throw std::runtime_error("Native server filter settings signature matched multiple sites");
            ++it;
        }
    }
    if(matches!=1 || foundAddress+ExtendedApplyCode.size()>imageSize)
        throw std::runtime_error("This dedicated-server build's native filter setup has not been verified");
    return foundAddress;
}
inline void Verify(std::span<const unsigned char> code) {
    if(code.size()!=ApplyCode.size() || !std::equal(code.begin(),code.end(),ApplyCode.begin()))
        throw std::runtime_error("The native server filter settings method changed");
}
static_assert(std::equal(ApplyCode.begin(),ApplyCode.end(),ExtendedApplyCode.begin()));
static_assert(std::ranges::all_of(Builds,[](const auto& build){
    return build.ApplyAddress+ApplyCode.size()<=build.ImageSize;
}));
}
