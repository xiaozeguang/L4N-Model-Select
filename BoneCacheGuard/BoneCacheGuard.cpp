#include <cstdint>
#include "l4n_plugin.h"

using Size = decltype(sizeof(0));

// These imports let the plugin build with the available x86 compiler and SDK header.
extern "C" {
__declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t*);
__declspec(dllimport) int __stdcall GetModuleHandleExW(unsigned, const wchar_t*, void**);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
__declspec(dllimport) unsigned __stdcall GetModuleFileNameW(void*, wchar_t*, unsigned);
__declspec(dllimport) void* __stdcall GetCurrentProcess();
__declspec(dllimport) void* __stdcall CreateFileW(const wchar_t*, unsigned, unsigned, void*, unsigned, unsigned, void*);
__declspec(dllimport) int __stdcall ReadFile(void*, void*, unsigned, unsigned*, void*);
__declspec(dllimport) int __stdcall CloseHandle(void*);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char*);
__declspec(dllimport) int __stdcall CompareStringOrdinal(const wchar_t*, int, const wchar_t*, int, int);
__declspec(dllimport) int __stdcall VirtualProtect(void*, Size, unsigned, unsigned*);
__declspec(dllimport) int __stdcall FlushInstructionCache(void*, const void*, Size);
__declspec(dllimport) long __stdcall BCryptOpenAlgorithmProvider(void**, const wchar_t*, const wchar_t*, unsigned);
__declspec(dllimport) long __stdcall BCryptCreateHash(void*, void**, unsigned char*, unsigned, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptHashData(void*, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptFinishHash(void*, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptDestroyHash(void*);
__declspec(dllimport) long __stdcall BCryptCloseAlgorithmProvider(void*, unsigned);
int __cdecl atexit(void (__cdecl*)()) { return 0; }
}

namespace {

static_assert(sizeof(void*) == 4);

constexpr unsigned cacheManagerRva = 0x8811c8;
constexpr unsigned checkResourceRva = 0x504e32;
constexpr unsigned unlockAndReturnRva = 0x504e22;
constexpr unsigned releaseLockedResourceRva = 0x504e38;
constexpr unsigned unlinkResourceRva = 0x504e43;
constexpr unsigned imageSize = 0x982000;
constexpr unsigned serverTimestamp = 0x6afccca0;
constexpr unsigned char expectedSha256[] = {
    0x6c, 0x54, 0x38, 0x84, 0x96, 0x1f, 0x87, 0xb8, 0xa8, 0x6c, 0xeb, 0xfc, 0x98, 0x0e, 0xab, 0xc8,
    0x50, 0x1b, 0x63, 0x38, 0x73, 0x97, 0xf1, 0xee, 0x58, 0x3d, 0x9e, 0x32, 0xce, 0xcc, 0x99, 0x50,
};
constexpr unsigned char expectedResourceCheck[] = {
    0x66, 0x83, 0x38, 0x00, 0x74, 0x0b, 0x8b, 0x45, 0x08, 0x50, 0x8b, 0xce,
};
constexpr unsigned char expectedUnlock[] = {
    0x8b, 0x06, 0x8b, 0x50, 0x08, 0x8b, 0xce, 0xff, 0xd2, 0x5f, 0x5e, 0x5b, 0x5d, 0xc2, 0x04, 0x00,
};

std::uintptr_t cacheManager;
std::uintptr_t unlockAndReturn;
std::uintptr_t releaseLockedResource;
std::uintptr_t unlinkResource;
volatile unsigned skippedRequests;
bool armed;
bool rejected;

bool EqualBytes(const unsigned char* lhs, const unsigned char* rhs, Size length) {
    for (Size i = 0; i < length; ++i) {
        if (lhs[i] != rhs[i]) return false;
    }
    return true;
}

void Say(const char* message) {
    using ConsoleMessage = void (__cdecl*)(const char*, ...);
    void* tier = GetModuleHandleW(L"tier0.dll");
    const auto print = tier ? reinterpret_cast<ConsoleMessage>(GetProcAddress(tier, "Msg")) : nullptr;
    if (print) print("[BoneCacheGuard] %s\n", message);
    else OutputDebugStringA(message);
}

bool MatchesServerFile(void* module) {
    wchar_t path[260];
    const unsigned length = GetModuleFileNameW(module, path, 260);
    constexpr wchar_t suffix[] = L"\\left4dead2\\bin\\server.dll";
    constexpr unsigned suffixLength = sizeof(suffix) / sizeof(suffix[0]) - 1;
    if (length < suffixLength || length >= 260 ||
        CompareStringOrdinal(path + length - suffixLength, suffixLength, suffix, suffixLength, 1) != 2) {
        return false;
    }
    void* file = CreateFileW(path, 0x80000000, 5, nullptr, 3, 0x08000000, nullptr);
    if (file == reinterpret_cast<void*>(-1)) return false;
    void* provider = nullptr;
    void* hash = nullptr;
    unsigned char digest[32];
    unsigned char buffer[2048];
    bool ok = BCryptOpenAlgorithmProvider(&provider, L"SHA256", nullptr, 0) >= 0 &&
        BCryptCreateHash(provider, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    while (ok) {
        unsigned count = 0;
        ok = ReadFile(file, buffer, sizeof(buffer), &count, nullptr) != 0;
        if (!ok || count == 0) break;
        ok = BCryptHashData(hash, buffer, count, 0) >= 0;
    }
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0 &&
        EqualBytes(digest, expectedSha256, sizeof(digest));
    if (hash) BCryptDestroyHash(hash);
    if (provider) BCryptCloseAlgorithmProvider(provider, 0);
    CloseHandle(file);
    return ok;
}

// The native caller already holds the manager lock and has resolved EAX to
// a cache slot. Use its own unlock path before any unlink or accounting.
__declspec(naked) void CheckBoneCacheResource() {
    __asm {
        cmp esi, dword ptr [cacheManager]
        jne originalCheck
        cmp dword ptr [eax + 4], 0
        jne originalCheck
        lock inc dword ptr [skippedRequests]
        jmp dword ptr [unlockAndReturn]
    originalCheck:
        cmp word ptr [eax], 0
        je unpinned
        jmp dword ptr [releaseLockedResource]
    unpinned:
        jmp dword ptr [unlinkResource]
    }
}

bool HasExpectedCode(const unsigned char* image) {
    const unsigned pe = *reinterpret_cast<const unsigned*>(image + 0x3c);
    return pe >= 64 && pe <= 4096 &&
        *reinterpret_cast<const unsigned*>(image + pe) == 0x4550 &&
        *reinterpret_cast<const unsigned short*>(image + pe + 4) == 0x14c &&
        *reinterpret_cast<const unsigned*>(image + pe + 8) == serverTimestamp &&
        *reinterpret_cast<const unsigned*>(image + pe + 0x50) == imageSize &&
        EqualBytes(image + checkResourceRva, expectedResourceCheck, sizeof(expectedResourceCheck)) &&
        EqualBytes(image + unlockAndReturnRva, expectedUnlock, sizeof(expectedUnlock));
}

bool Install(void* module) {
    auto* image = static_cast<unsigned char*>(module);
    if (!MatchesServerFile(module) || !HasExpectedCode(image)) return false;

    void* pinned = nullptr;
    constexpr unsigned pinFromAddress = 5;
    if (!GetModuleHandleExW(pinFromAddress, reinterpret_cast<const wchar_t*>(&armed), &pinned)) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    cacheManager = base + cacheManagerRva;
    unlockAndReturn = base + unlockAndReturnRva;
    releaseLockedResource = base + releaseLockedResourceRva;
    unlinkResource = base + unlinkResourceRva;

    unsigned char* site = image + checkResourceRva;
    constexpr unsigned size = 6;
    unsigned protection = 0;
    if (!VirtualProtect(site, size, 0x40, &protection)) return false;
    const auto jump = reinterpret_cast<std::uintptr_t>(&CheckBoneCacheResource) - (base + checkResourceRva + 5);
    site[0] = 0xe9;
    for (unsigned i = 0; i < 4; ++i) site[1 + i] = static_cast<unsigned char>(jump >> (8 * i));
    site[5] = 0x90;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), site, size) != 0;
    if (!flushed) {
        for (unsigned i = 0; i < size; ++i) site[i] = expectedResourceCheck[i];
        FlushInstructionCache(GetCurrentProcess(), site, size);
    }
    unsigned unused = 0;
    if (!VirtualProtect(site, size, protection, &unused)) Say("Could not restore original code-page permissions.");
    return flushed;
}

void InstallIfLoaded() {
    if (armed || rejected) return;
    void* module = GetModuleHandleW(L"server.dll");
    if (!module) return;
    armed = Install(module);
    rejected = !armed;
    Say(armed ? "Installed for the matched local server.dll." : "Inactive: server build or instructions did not match.");
}

struct GuardPlugin final : IL4NPlugin {
    static void operator delete(void*) noexcept {}
    const char* GetName() override { return "Bone Cache Guard"; }
    const char* GetVersion() override { return "0.1-test"; }
    void OnModuleLoaded(const char*, std::uintptr_t) override { InstallIfLoaded(); }
    void OnGameLaunch() override { InstallIfLoaded(); }
};

}  // namespace

extern "C" __declspec(dllexport) IL4NPlugin* GetL4NPluginInstance() {
    static GuardPlugin plugin;
    return &plugin;
}
