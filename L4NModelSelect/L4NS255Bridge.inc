// Included by L4NModelSelect.cpp. The bridge intercepts only L4NS's common
// survivor body lookup. L4N still owns the assignment, the arms, and its cache.
constexpr char pairedDirectory[] = "milltina_air_startup";
constexpr char lowRoot[] = "models/l4n/s/milltina_air_startup/";
constexpr char extendedRoot[] = "models/l4n/s/milltina_air_startup/extended/";

struct ModelPair {
    const char* stem;
    unsigned lowChecksum;
    unsigned highChecksum;
    unsigned char role;
};

// Compiled model checksums from Milltina_L4NS255_配对素材_0.3.5.vpk and
// stock survivor roles from the verified L4N build.
constexpr ModelPair modelPairs[] = {
    {"survivor_namvet",    0x6acb7bf8, 0x564dc1d7, 6},
    {"survivor_teenangst", 0xc1953120, 0x7d7e1932, 7},
    {"survivor_biker",     0xb82c5728, 0x234b89fb, 8},
    {"survivor_manager",   0x851e222d, 0x6fbef0c0, 9},
    {"survivor_gambler",   0xdb31e2e1, 0xf4514496, 2},
    {"survivor_producer",  0x7c4b7429, 0xbb2ee117, 3},
    {"survivor_coach",     0xc9d6987b, 0x943b188e, 4},
    {"survivor_mechanic",  0x2ac7d690, 0xf731ae09, 5},
};

constexpr unsigned char evoHash[] = {
    0xba, 0xb2, 0xf0, 0x5f, 0xb6, 0x9b, 0x9d, 0xce, 0xb1, 0x3d, 0x39, 0xb1, 0x49, 0x84, 0x57, 0xec,
    0xae, 0xcd, 0xd7, 0x52, 0xbf, 0x65, 0x74, 0xa7, 0xd3, 0x0e, 0x53, 0xc5, 0x33, 0x67, 0xe5, 0xf3,
};

constexpr std::uintptr_t l4nsBodyCallRva = 0xc4721;
constexpr std::uintptr_t l4nsBodyStoreCallRva = 0xc473e;
constexpr std::uintptr_t originalResolverRva = 0xd2920;
constexpr std::uintptr_t originalBodyStoreRva = 0xc34c0;
constexpr std::uintptr_t clientModelInfoRva = 0x230d9c;
constexpr std::uintptr_t roleLookupRva = 0xcdb50;
constexpr std::uintptr_t boneCvarParentRva = 0x22d954;
constexpr std::uintptr_t evoBoneStatusRva = 0x1d77f0;

using NativeL4NSResolver = int (__thiscall*)(void*, const char*, unsigned, int);
using NativeL4NSRoleLookup = const unsigned char* (__cdecl*)(int);
using NativeL4NSBodyStore = void (__thiscall*)(void*, unsigned, unsigned);

const unsigned char* evoBase;
bool bridgeInstalled;
bool bridgeRejectedEvo;
constexpr unsigned noThreadSlot = ~0u;
unsigned pendingBodySlot = noThreadSlot;

const ModelPair* MatchPairedBody(const char* path, unsigned length) {
    if (length >= 128) return nullptr;
    for (const auto& pair : modelPairs) {
        char expected[128];
        const char* end = Append(Append(Append(expected, lowRoot), pair.stem), ".mdl");
        if (length == static_cast<unsigned>(end - expected) && Equal(path, expected)) return &pair;
    }
    return nullptr;
}

bool HeaderMatches(const ReadOnlyGameFiles& files, const char* path, unsigned checksum, unsigned bones) {
    StudioHeaderPrefix header;
    return files.ReadPrefix(path, &header, sizeof(header)) == sizeof(header) &&
           header.magic == idst && header.version == 49 && header.checksum == checksum && header.bones == bones &&
           header.name[sizeof(header.name) - 1] == '\0' && Equal(header.name, path + sizeof("models/") - 1);
}

bool ValidateMountedPair(const char* lowModel, const ModelPair& pair, char (&highModel)[128]) {
    ReadOnlyGameFiles files{};
    if (!ResolveGameFiles(files) || !HeaderMatches(files, lowModel, pair.lowChecksum, 127)) return false;
    char* highExtension = Append(Append(highModel, extendedRoot), pair.stem);
    Append(highExtension, ".mdl");
    if (!HeaderMatches(files, highModel, pair.highChecksum, 255)) return false;

    struct Part { const char* extension; unsigned checksumWord; };
    constexpr Part parts[] = {{".vvd", 2}, {".dx90.vtx", 4}, {".phy", 3}};
    for (const auto& part : parts) {
        Append(highExtension, part.extension);
        unsigned words[5];
        if (files.ReadPrefix(highModel, words, sizeof(words)) != sizeof(words) || words[part.checksumWord] != pair.highChecksum) {
            return false;
        }
    }
    Append(highExtension, ".mdl");
    return true;
}

bool ConnectEvoModule() {
    if (evoBase) return true;
    if (bridgeRejectedEvo) return false;
    void* module = GetModuleHandleW(L"L4d2evomodel.dll");
    if (!module) return false;
    if (!ModuleMatches(module, evoHash)) {
        bridgeRejectedEvo = true;
        Print("L4NS255 bridge requires the verified Evo model module.\n");
        return false;
    }
    evoBase = static_cast<const unsigned char*>(module);
    return true;
}

const char* ExtendedModelBlocker(bool* retry = nullptr) {
    if (retry) *retry = false;
    if (!bridgeInstalled) return "L4NS model bridge was not installed";
    if (!ConnectEvoModule()) return "the matching EVO model module is unavailable";
    const auto* boneCvar = Global<const unsigned char*>(boneCvarParentRva);
    int setting = 0;
    int expansion = 0;
    if (!boneCvar || !Read(boneCvar + 0x30, setting) || setting != 1) return "l4n_bonesetup_patch must be 1";
    if (!Read(evoBase + evoBoneStatusRva, expansion) || expansion != 1) {
        if (retry) *retry = expansion == 0;
        return "EVO bone expansion is not active";
    }
    if (!Global<void*>(clientModelInfoRva)) {
        if (retry) *retry = true;
        return "the client model registry is not ready";
    }
    return nullptr;
}

int ResolveBodyWith(NativeL4NSResolver original, NativeL4NSRoleLookup lookupRole,
                    void* owner, const char* path, unsigned length, int retain, bool& retry) {
    retry = false;
    const auto* pair = MatchPairedBody(path, length);
    if (!pair) return original(owner, path, length, retain);

    if (const char* why = ExtendedModelBlocker(&retry)) {
        static bool reported = false;
        if (!reported) {
            Print("L4NS255 load deferred (%s)%s.\n", why, retry ? "; will retry on survivor update" : "");
            reported = true;
        }
        return -1;
    }
    char highModel[128];
    if (!ValidateMountedPair(path, *pair, highModel)) {
        Print("L4NS255 model pair is missing or mismatched for %s.\n", path);
        return -1;
    }

    // Keep the loaded body in the L4NS registry so its normal switch and
    // restore paths can recognize it and manage its references.
    const unsigned highLength = length + sizeof(extendedRoot) - sizeof(lowRoot);
    const int index = original(owner, highModel, highLength, retain);
    if (index >= -1 || index < -32768) {
        Print("L4NS could not register %s as a survivor replacement (index=%d).\n", highModel, index);
        return -1;
    }
    unsigned char role = 0;
    const auto* nativeRole = lookupRole(index);
    if (!nativeRole || !Read(nativeRole, role) || role != pair->role) {
        Print("L4NS did not recognize the survivor slot for %s (role=%u, expected=%u).\n",
              highModel, static_cast<unsigned>(role), static_cast<unsigned>(pair->role));
        return -1;
    }
    Print("L4NS255 body %s index=%d bones=255 role=%u\n", highModel, index, static_cast<unsigned>(role));
    return index;
}

int __fastcall ResolvePairedBody(void* owner, void*, const char* path, unsigned length, int retain) {
    const auto original = reinterpret_cast<NativeL4NSResolver>(base + originalResolverRva);
    const auto role = reinterpret_cast<NativeL4NSRoleLookup>(base + roleLookupRva);
    bool retry = false;
    const int index = ResolveBodyWith(original, role, owner, path, length, retain, retry);
    TlsSetValue(pendingBodySlot, retry ? &pendingBodySlot : nullptr);
    return index;
}

void StoreBodyWith(NativeL4NSBodyStore original, void* record, unsigned index, unsigned role, bool retry) {
    // The native record starts with role 0. A stock index with a committed
    // survivor role makes subsequent updates skip resolution for that role.
    original(record, index, index == 0 && retry ? 0 : role);
}

void __fastcall StorePairedBody(void* record, void*, unsigned index, unsigned role) {
    const bool retry = TlsGetValue(pendingBodySlot) != nullptr;
    if (retry) TlsSetValue(pendingBodySlot, nullptr);
    const auto original = reinterpret_cast<NativeL4NSBodyStore>(base + originalBodyStoreRva);
    StoreBodyWith(original, record, index, role, retry);
}

bool CheckBridgeCall(const unsigned char* image) {
    constexpr unsigned char original[] = {
        0xe8, 0xfa, 0xe1, 0x00, 0x00, 0x8b, 0x4d, 0x94, 0x33, 0xd2, 0x83, 0xf8, 0xff, 0x0f, 0xb6, 0x09,
        0x51, 0x0f, 0xb7, 0xc8, 0x0f, 0x45, 0xd1, 0x8b, 0xcf, 0x0f, 0xb7, 0xc2, 0x50, 0xe8, 0x7d, 0xed, 0xff, 0xff,
    };
    unsigned char actual[sizeof(original)];
    return ReadBytes(image + l4nsBodyCallRva, actual, sizeof(actual)) && EqualBytes(actual, original, sizeof(actual));
}

void RedirectBodyCall(unsigned char* call, std::uintptr_t target) {
    const auto relative = target - reinterpret_cast<std::uintptr_t>(call + 5);
    auto* displacement = static_cast<volatile unsigned char*>(call + 1);
    for (unsigned byte = 0; byte < 4; ++byte) displacement[byte] = static_cast<unsigned char>(relative >> (8 * byte));
}

void InstallModelBridge() {
    if (bridgeInstalled || !base || GetModuleHandleW(L"client.dll") || !CheckBridgeCall(base)) return;

    // Installed at L4N plugin discovery, before the client can resolve models.
    // Pin this plugin for the lifetime of the process because the call remains
    // live until the host shuts down.
    constexpr unsigned pinFromAddress = 5;
    void* pinned = nullptr;
    if (!GetModuleHandleExW(pinFromAddress, reinterpret_cast<const wchar_t*>(&bridgeInstalled), &pinned)) return;
    pendingBodySlot = TlsAlloc();
    if (pendingBodySlot == noThreadSlot) return;
    auto* call = base + l4nsBodyCallRva;
    constexpr auto span = l4nsBodyStoreCallRva - l4nsBodyCallRva + 5;
    constexpr unsigned enableCodeWrite = 0x40;
    unsigned protection = 0;
    if (!VirtualProtect(call, span, enableCodeWrite, &protection)) {
        TlsFree(pendingBodySlot);
        pendingBodySlot = noThreadSlot;
        return;
    }
    RedirectBodyCall(call, reinterpret_cast<std::uintptr_t>(&ResolvePairedBody));
    RedirectBodyCall(base + l4nsBodyStoreCallRva, reinterpret_cast<std::uintptr_t>(&StorePairedBody));
    FlushInstructionCache(GetCurrentProcess(), call, span);
    unsigned unused = 0;
    if (!VirtualProtect(call, span, protection, &unused)) Print("Could not restore the L4NS call sites' protection.\n");
    bridgeInstalled = true;
}
