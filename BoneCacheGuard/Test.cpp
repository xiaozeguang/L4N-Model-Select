#include "BoneCacheGuard.cpp"

extern "C" {
__declspec(dllimport) void* __stdcall LoadLibraryExW(const wchar_t*, void*, unsigned);
__declspec(dllimport) unsigned __stdcall GetEnvironmentVariableW(const wchar_t*, wchar_t*, unsigned);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
}

namespace {

struct Slot {
    unsigned short lockCount;
    unsigned short revision;
    std::uintptr_t resource;
};

static_assert(sizeof(Slot) == 8);

__declspec(naked) void Skipped() {
    __asm {
        mov eax, 1
        ret
    }
}

__declspec(naked) void UnlockedSlot() {
    __asm {
        mov eax, 2
        ret
    }
}

__declspec(naked) void LockedSlot() {
    __asm {
        mov eax, 3
        ret
    }
}

unsigned Branch(std::uintptr_t manager, Slot* slot) {
    unsigned answer;
    __asm {
        push esi
        mov esi, manager
        mov eax, slot
        call CheckBoneCacheResource
        mov answer, eax
        pop esi
    }
    return answer;
}

unsigned Verify() {
    // Map the installed image without running its initialization or the game.
    wchar_t path[260];
    unsigned length = GetEnvironmentVariableW(L"L4D2_GUARD_TEST_DLL", path, 260);
    if (!length || length >= 260) return 1;
    auto* dll = static_cast<unsigned char*>(LoadLibraryExW(path, nullptr, 0));
    if (!dll) return 12;
    const auto factory = reinterpret_cast<GetL4NPluginInstanceFunc>(GetProcAddress(dll, "GetL4NPluginInstance"));
    IL4NPlugin* plugin = factory ? factory() : nullptr;
    if (!plugin || plugin->GetInterfaceVersion() != 2) return 13;

    length = GetEnvironmentVariableW(L"L4D2_GUARD_TEST_SERVER", path, 260);
    if (!length || length >= 260) return 1;
    auto* server = static_cast<unsigned char*>(LoadLibraryExW(path, nullptr, 1));
    if (!server || !MatchesServerFile(server) || !HasExpectedCode(server)) return 2;
    plugin->OnModuleLoaded("server", reinterpret_cast<std::uintptr_t>(server));
    auto* site = server + checkResourceRva;
    if (site[0] != 0xe9 || site[5] != 0x90) return 3;
    const auto offset = static_cast<std::uintptr_t>(site[1]) |
        (static_cast<std::uintptr_t>(site[2]) << 8) |
        (static_cast<std::uintptr_t>(site[3]) << 16) |
        (static_cast<std::uintptr_t>(site[4]) << 24);
    const auto target = reinterpret_cast<std::uintptr_t>(site + 5) + offset;
    const auto dllBase = reinterpret_cast<std::uintptr_t>(dll);
    const unsigned dllPe = *reinterpret_cast<const unsigned*>(dll + 0x3c);
    const unsigned dllImageSize = *reinterpret_cast<const unsigned*>(dll + dllPe + 0x50);
    if (target < dllBase || target - dllBase >= dllImageSize) return 4;
    if (HasExpectedCode(server) || Install(server)) return 5;

    // Run the actual x86 guard with stand-ins for the native return paths.
    unlockAndReturn = reinterpret_cast<std::uintptr_t>(&Skipped);
    releaseLockedResource = reinterpret_cast<std::uintptr_t>(&LockedSlot);
    unlinkResource = reinterpret_cast<std::uintptr_t>(&UnlockedSlot);
    Slot slot{0, 2, 0};
    if (Branch(cacheManager, &slot) != 1 || skippedRequests != 1) return 6;
    slot.lockCount = 1;
    if (Branch(cacheManager, &slot) != 1 || skippedRequests != 2) return 7;
    slot.resource = 1;
    if (Branch(cacheManager, &slot) != 3 || skippedRequests != 2) return 8;
    slot.lockCount = 0;
    if (Branch(cacheManager, &slot) != 2 || skippedRequests != 2) return 9;
    slot.resource = 0;
    if (Branch(cacheManager + 4, &slot) != 2 || skippedRequests != 2) return 10;
    if (slot.lockCount != 0 || slot.revision != 2 || slot.resource != 0) return 11;
    return 0;
}

}  // namespace

extern "C" void __cdecl TestMain() { ExitProcess(Verify()); }
