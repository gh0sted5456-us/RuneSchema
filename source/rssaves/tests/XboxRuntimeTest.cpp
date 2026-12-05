// The Game Pass save lane hooks xgameruntime.dll only for builds whose save slots were read and verified.
// Windows updates that runtime on its own: when a verified build stops being accepted, RSSaves stops
// protecting refused characters and Game Pass players are kept out of their world.
#include "../src/XboxBlobDispatch.h"
#include <cstdlib>
#include <iostream>

static void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

int main() {
    Check(j4s::xbox::KnownRuntime(0x1f76b015), "Gaming Runtime 10.0.26100.9656 stays accepted");
    Check(j4s::xbox::KnownRuntime(0x7e5622b5), "Gaming Runtime 10.0.26100.9681 (2026-12-05 update) is accepted");
    Check(!j4s::xbox::KnownRuntime(0) && !j4s::xbox::KnownRuntime(0x12345678), "an unverified runtime build is refused");
    // A test process does not load the game runtime, so the log helper reports no build rather than guessing.
    Check(GetModuleHandleW(L"xgameruntime.dll") || j4s::xbox::RuntimeTimestamp() == 0, "no runtime loaded reads as build 0");
    std::cout << "RSSaves accepts the verified Gaming Runtime builds and refuses unverified ones.\n";
}
