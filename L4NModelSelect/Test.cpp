#define L4N_MODEL_SELECT_TEST
#include "L4NModelSelect.cpp"

extern "C" {
__declspec(dllimport) void* __stdcall LoadLibraryExW(const wchar_t*, void*, unsigned);
__declspec(dllimport) unsigned __stdcall GetEnvironmentVariableW(const wchar_t*, wchar_t*, unsigned);
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
void* __cdecl memset(void*, int, ByteCount);
}

#pragma function(memset)
extern "C" void* __cdecl memset(void* buffer, int value, ByteCount size) {
    auto* bytes = static_cast<volatile unsigned char*>(buffer);
    for (ByteCount i = 0; i < size; ++i) bytes[i] = static_cast<unsigned char>(value);
    return buffer;
}

namespace {

L4NString Inline(const char* text) {
    L4NString value{};
    value.capacity = 15;
    value.length = Append(value.storage.small, text) - value.storage.small;
    return value;
}

L4NString Heap(const char* text) {
    L4NString value{};
    const char* end = text;
    while (*end) ++end;
    value.storage.heap = text;
    value.length = end - text;
    value.capacity = value.length;
    return value;
}

alignas(4) unsigned char testImage[0x240000];
unsigned testBones = 127;
unsigned filesClosed = 0;
unsigned fakeSidecarChecksum = 0x7d7e1932;
unsigned char fakeRole = 7;
bool wrongGeometryPath = false;
struct TestResolver {
    static constexpr char normal[] = "models/l4n/s/cazalis/survivor_teenangst.mdl";
    static constexpr char extended[] = "models/l4n/s/milltina_air_startup/extended/survivor_teenangst.mdl";
    int extendedIndex = -42;
    unsigned calls = 0;

    static int __fastcall Lookup(void* owner, void*, const char* path, unsigned length, int retain) {
        auto& mock = *static_cast<TestResolver*>(owner);
        ++mock.calls;
        if (retain != 0) return -1;
        if (length == sizeof(normal) - 1 && Equal(path, normal)) return -16;
        if (length == sizeof(extended) - 1 && Equal(path, extended)) return mock.extendedIndex;
        return -1;
    }

    static const unsigned char* __cdecl Role(int index) { return index == -42 ? &fakeRole : nullptr; }
};

struct TestBodyRecord {
    unsigned index;
    unsigned role;

    static void __fastcall Store(void* owner, void*, unsigned index, unsigned role) {
        *static_cast<TestBodyRecord*>(owner) = {index, role};
    }
};

struct TestBaseFileSystem {
    virtual int ReadFile(void* buffer, int bytes, void* handle) {
        if (bytes == sizeof(StudioHeaderPrefix)) {
            auto* header = static_cast<StudioHeaderPrefix*>(buffer);
            header->magic = idst;
            header->version = 49;
            header->bones = handle == this ? testBones : handle == &testBones ? 127 : 255;
            header->checksum = handle == &testBones ? 0xc1953120 : 0x7d7e1932;
            for (char& byte : header->name) byte = '\0';
            if (handle == &testBones) {
                Append(header->name, "l4n/s/milltina_air_startup/survivor_teenangst.mdl");
            } else if (handle == &filesClosed) {
                Append(header->name, wrongGeometryPath ? "survivors/survivor_teenangst.mdl" :
                       TestResolver::extended + sizeof("models/") - 1);
            }
        } else if (bytes == 20 && handle == &fakeSidecarChecksum) {
            auto* words = static_cast<unsigned*>(buffer);
            for (unsigned i = 0; i < 5; ++i) words[i] = fakeSidecarChecksum;
        } else {
            return 0;
        }
        return bytes;
    }
    virtual void Unused() {}
    virtual void* Open(const char* path, const char* mode, const char* searchPath) {
        if (!Equal(mode, "rb") || !Equal(searchPath, "GAME")) return nullptr;
        if (Equal(path, "models/l4n/s/cazalis/survivor_teenangst.mdl")) return this;
        if (Equal(path, "models/l4n/s/milltina_air_startup/survivor_teenangst.mdl")) return &testBones;
        if (Equal(path, TestResolver::extended)) return &filesClosed;
        if (Equal(path, "models/l4n/s/milltina_air_startup/extended/survivor_teenangst.vvd") ||
            Equal(path, "models/l4n/s/milltina_air_startup/extended/survivor_teenangst.dx90.vtx") ||
            Equal(path, "models/l4n/s/milltina_air_startup/extended/survivor_teenangst.phy")) return &fakeSidecarChecksum;
        return nullptr;
    }
    virtual void Close(void*) { ++filesClosed; }
};

struct TestFileSystem {
    void* appSystem = nullptr;
    TestBaseFileSystem baseFiles;
};
static_assert(sizeof(TestFileSystem) == 8);

unsigned RunTests() {
    wchar_t pluginPath[260];
    const unsigned pluginPathLength = GetEnvironmentVariableW(L"L4N_MODEL_SELECT_TEST_DLL", pluginPath, 260);
    if (!pluginPathLength || pluginPathLength >= 260) return 15;
    void* dll = LoadLibraryExW(pluginPath, nullptr, 0);
    const auto factory = dll ? reinterpret_cast<GetL4NPluginInstanceFunc>(GetProcAddress(dll, "GetL4NPluginInstance")) : nullptr;
    const auto plugin = factory ? factory() : nullptr;
    if (!plugin || plugin->GetInterfaceVersion() != 2 || !Equal(plugin->GetVersion(), "1.0")) return 1;

    wchar_t nativePath[260];
    const unsigned size = GetEnvironmentVariableW(L"L4N_MODEL_SELECT_TEST_NATIVE", nativePath, 260);
    if (!size || size >= 260) return 2;
    // Inspect the real build mapping without calling its DLL entry point or code.
    constexpr unsigned dontResolveReferences = 1;
    void* native = LoadLibraryExW(nativePath, nullptr, dontResolveReferences);
    if (!native || !ValidBuild(native) || !CheckBridgeCall(static_cast<unsigned char*>(native))) return 3;
    if (ValidBuild(GetModuleHandleW(nullptr))) return 4;
    const unsigned evoPathLength = GetEnvironmentVariableW(L"L4N_MODEL_SELECT_TEST_EVO", nativePath, 260);
    if (!evoPathLength || evoPathLength >= 260) return 16;
    void* evo = LoadLibraryExW(nativePath, nullptr, dontResolveReferences);
    if (!evo || !ModuleMatches(evo, evoHash)) return 17;

    L4NString dirs[] = {Inline("cazalis"), Heap("milltina婚纱睡衣"), Inline("cazalis_alt")};
    NameNode head{};
    NameNode first{&head, &head, &head, 0, 0, dirs[0], Inline("Cazalis")};
    NameNode second{&head, &head, &head, 0, 0, dirs[1], Heap("Milltina 婚纱睡衣")};
    NameNode third{&head, &head, &head, 0, 0, dirs[2], Inline("Cazalis")};
    head.isSentinel = 1;
    head.parent = &first;
    first.left = &second;
    first.right = &third;
    ModelList list{0, dirs, dirs + 3, dirs + 3, &head};
    if (ReadChoices(list) != 3) return 5;
    unsigned matches[maxModels];
    if (FindChoices("cazalis", 3, matches) != 1 || matches[0] != 0) return 6;
    if (FindChoices("CAZALIS", 3, matches) != 2) return 7;
    if (FindChoices("MILLTINA 婚纱睡衣", 3, matches) != 1 || matches[0] != 1) return 8;
    if (FindChoices("unknown", 3, matches) != 0) return 9;
    if (FindChoices("cazalis_alt", 3, matches) != 1 || matches[0] != 2) return 10;

    base = testImage;
    TestFileSystem filesystem;
    *reinterpret_cast<TestFileSystem**>(base + filesystemRva) = &filesystem;
    *reinterpret_cast<L4NString*>(base + rootRva) = Inline("models/l4n/s/");
    if (!CheckModelBones(choices[0]) || filesClosed != 1) return 11;
    testBones = 255;
    if (CheckModelBones(choices[0]) || filesClosed != 2) return 12;
    if (CheckModelBones(choices[1]) || filesClosed != 2) return 13;
    list.end = nullptr;
    if (ReadChoices(list) != 0) return 14;
    constexpr char lowPath[] = "models/l4n/s/milltina_air_startup/survivor_teenangst.mdl";
    auto* pair = MatchPairedBody(lowPath, sizeof(lowPath) - 1);
    if (!pair || MatchPairedBody(lowPath, sizeof(lowPath) - 2)) return 18;
    if (MatchPairedBody("models/survivors/survivor_teenangst.mdl", 39)) return 19;
    char highPath[128];
    if (!ValidateMountedPair(lowPath, *pair, highPath) || !Equal(highPath, TestResolver::extended)) return 20;
    wrongGeometryPath = true;
    if (ValidateMountedPair(lowPath, *pair, highPath)) return 28;
    wrongGeometryPath = false;
    constexpr char highPathInput[] = "models/l4n/s/milltina_air_startup/survivor_teenangst.evo.mdl";
    if (MatchPairedBody(highPathInput, sizeof(highPathInput) - 1) ||
        MatchPairedBody(TestResolver::extended, sizeof(TestResolver::extended) - 1)) return 26;
    fakeSidecarChecksum = 1;
    if (ValidateMountedPair(lowPath, *pair, highPath)) return 21;
    TestResolver mock;
    const auto resolver = reinterpret_cast<NativeL4NSResolver>(&TestResolver::Lookup);
    bool retry = true;
    if (ResolveBodyWith(resolver, TestResolver::Role, &mock, lowPath, sizeof(lowPath) - 1, 0, retry) != -1 || mock.calls || retry) return 22;
    alignas(4) unsigned char testBoneCvar[0x34]{};
    *reinterpret_cast<int*>(testBoneCvar + 0x30) = 1;
    *reinterpret_cast<unsigned char**>(base + boneCvarParentRva) = testBoneCvar;
    *reinterpret_cast<void**>(base + clientModelInfoRva) = testImage;
    evoBase = testImage;
    bridgeInstalled = true;
    const auto store = reinterpret_cast<NativeL4NSBodyStore>(&TestBodyRecord::Store);
    TestBodyRecord record{};
    if (ResolveBodyWith(resolver, TestResolver::Role, &mock, lowPath, sizeof(lowPath) - 1, 0, retry) != -1 || mock.calls || !retry) return 30;
    StoreBodyWith(store, &record, 0, 7, retry);
    if (record.index != 0 || record.role != 0) return 31;
    *reinterpret_cast<int*>(base + evoBoneStatusRva) = 1;
    fakeSidecarChecksum = 0x7d7e1932;
    const int index = ResolveBodyWith(resolver, TestResolver::Role, &mock, lowPath, sizeof(lowPath) - 1, 0, retry);
    if (index != -42 || mock.calls != 1 || retry) return 23;
    StoreBodyWith(store, &record, static_cast<unsigned short>(index), 7, retry);
    if (record.index != static_cast<unsigned short>(-42) || record.role != 7) return 32;
    mock.extendedIndex = 0x7c42;
    if (ResolveBodyWith(resolver, TestResolver::Role, &mock, lowPath, sizeof(lowPath) - 1, 0, retry) != -1 || mock.calls != 2 || retry) return 24;
    mock.extendedIndex = -42;
    fakeRole = 0;
    if (ResolveBodyWith(resolver, TestResolver::Role, &mock, lowPath, sizeof(lowPath) - 1, 0, retry) != -1 || mock.calls != 3 || retry) return 29;
    *reinterpret_cast<int*>(base + evoBoneStatusRva) = 2;
    if (!ExtendedModelBlocker(&retry) || retry) return 25;
    StoreBodyWith(store, &record, 0, 7, retry);
    if (record.index != 0 || record.role != 7) return 33;
    if (ResolveBodyWith(resolver, TestResolver::Role, &mock, TestResolver::normal, sizeof(TestResolver::normal) - 1, 0, retry) != -16 || mock.calls != 4 || retry) return 27;
    return 0;
}

}  // namespace

extern "C" void __cdecl TestMain() { ExitProcess(RunTests()); }
