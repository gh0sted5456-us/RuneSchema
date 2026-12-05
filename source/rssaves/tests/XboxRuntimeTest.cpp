// The Game Pass save lane hooks the XGameSave API by its GDK vtable slots, whatever Gaming Runtime build Windows
// has installed. A build-number pin once turned the lane off after a Windows update and kept Game Pass players out
// of their world, so this test checks the slot rules against a synthetic image and, when the machine has the
// Gaming Runtime, against the real one.
#include "../src/XboxBlobDispatch.h"
#include <cstdlib>
#include <cstring>
#include <iostream>

using namespace j4s::xbox;
static void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

int main() {
    // A synthetic runtime: [0x1000,0x2000) code, [0x2000,0x3000) data. The build timestamp plays no part.
    alignas(16) static std::byte image[0x3000]{};
    Runtime fake;
    fake.base = reinterpret_cast<uintptr_t>(image);
    fake.size = sizeof(image);
    IMAGE_SECTION_HEADER code{}, data{};
    code.VirtualAddress = 0x1000; code.Misc.VirtualSize = 0x1000; code.Characteristics = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_CNT_CODE;
    data.VirtualAddress = 0x2000; data.Misc.VirtualSize = 0x1000; data.Characteristics = IMAGE_SCN_MEM_READ;
    fake.sections = {code, data};
    Check(fake.Executable(image + 0x1000) && fake.Executable(image + 0x1fff), "code inside the runtime is accepted");
    Check(!fake.Executable(image + 0x2000) && !fake.Executable(image + 0x10), "data and headers are not code");
    static std::byte elsewhere[16]{};
    Check(!fake.Executable(elsewhere) && !fake.Contains(elsewhere), "a slot pointing outside the runtime (another hook) is refused");
    Check(fake.Contains(image + 0x2ff8, 8) && !fake.Contains(image + 0x2ffc, 8), "a vtable must fit inside the runtime");
    for (const DWORD timestamp : {DWORD{0x1f76b015}, DWORD{0x7e5622b5}, DWORD{0x12345678}}) {
        fake.timestamp = timestamp;
        Check(fake.Executable(image + 0x1800), "acceptance does not depend on the runtime build");
    }

    // Slots are swapped all together or not at all.
    void* table[4]{image + 0x1100, image + 0x1200, image + 0x1300, image + 0x1400};
    void* originals[2]{table[1], table[2]};
    void* hooks[2]{elsewhere, elsewhere + 8};
    Check(SwapSlots(table, 1, 2, originals, hooks) && table[1] == hooks[0] && table[2] == hooks[1] && table[3] == image + 0x1400,
          "both save slots are replaced");
    void* stale[2]{originals[0], originals[1]}; // table no longer holds these
    Check(!SwapSlots(table, 1, 2, stale, originals) && table[1] == hooks[0] && table[2] == hooks[1],
          "a slot that changed underneath is left alone, and so is its partner");

    // On a machine with the Windows Gaming Runtime, the real save API passes the same checks for every hooked slot.
    if (const auto module = LoadLibraryExW(L"xgameruntime.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        const auto runtime = Runtime::Inspect(module);
        Check(static_cast<bool>(runtime), "the installed Gaming Runtime image can be inspected");
        {   // The API object is released through runtime code, so it must go before the runtime is unloaded.
            SaveApi api;
            void* save[2]{};
            void* commits[commitSlots]{};
            if (api.Open(runtime, commitSlot + commitSlots - 1)) {
                Check(api.Slots(runtime, closeSlot, 2, save) && api.Slots(runtime, commitSlot, commitSlots, commits),
                      "the installed Gaming Runtime's save and commit slots point to its code");
                std::cout << "Installed Gaming Runtime build 0x" << std::hex << runtime.timestamp << std::dec << ": save slots verified.\n";
            } else std::cout << "Gaming Runtime present but its save API is unavailable outside a game; real-slot check skipped.\n";
        }
        FreeLibrary(module);
    } else std::cout << "No Windows Gaming Runtime on this machine; real-slot check skipped.\n";
    std::cout << "RSSaves hooks the Game Pass save API by GDK slot on any Gaming Runtime build.\n";
}
