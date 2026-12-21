// Test-only provider. The host is unrestricted and the remote guest is locked.
#include <cstdint>
#include <cstring>
static uint32_t mask=63;
extern "C" __declspec(dllexport) void SetTestMask(uint32_t value){mask=value;}
extern "C" __declspec(dllexport) uint32_t SettingsMenu_HelpyRestrictionsV1(){return mask;}
extern "C" __declspec(dllexport) int SettingsMenu_HelpyCanUseV1(const char* action,const char* who){
    if(!strcmp(who,"Allowed"))return 1;
    const auto active=!strcmp(who,"Guest")?15u:mask;
    const auto bit=!strcmp(action,"vault")?1u:!strcmp(action,"item_delivery")?2u:
        !strcmp(action,"teleport")?4u:!strcmp(action,"cheats")?8u:0u;
    return bit && !(active&bit);
}
