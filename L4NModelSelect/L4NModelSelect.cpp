#include <cstdint>
#include "l4n_plugin.h"

using ByteCount = decltype(sizeof(0));

// Win32 APIs used by this plugin. The build needs MSVC x86 and the L4N header.
extern "C" {
__declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t*);
__declspec(dllimport) int __stdcall GetModuleHandleExW(unsigned, const wchar_t*, void**);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
__declspec(dllimport) unsigned __stdcall GetModuleFileNameW(void*, wchar_t*, unsigned);
__declspec(dllimport) void* __stdcall GetCurrentProcess();
__declspec(dllimport) int __stdcall ReadProcessMemory(void*, const void*, void*, ByteCount, ByteCount*);
__declspec(dllimport) void* __stdcall CreateFileW(const wchar_t*, unsigned, unsigned, void*, unsigned, unsigned, void*);
__declspec(dllimport) int __stdcall ReadFile(void*, void*, unsigned, unsigned*, void*);
__declspec(dllimport) int __stdcall CloseHandle(void*);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char*);
__declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned, unsigned, const char*, int, wchar_t*, int);
__declspec(dllimport) int __stdcall CompareStringOrdinal(const wchar_t*, int, const wchar_t*, int, int);
__declspec(dllimport) int __stdcall VirtualProtect(void*, ByteCount, unsigned, unsigned*);
__declspec(dllimport) int __stdcall FlushInstructionCache(void*, const void*, ByteCount);
__declspec(dllimport) unsigned __stdcall TlsAlloc();
__declspec(dllimport) void* __stdcall TlsGetValue(unsigned);
__declspec(dllimport) int __stdcall TlsSetValue(unsigned, void*);
__declspec(dllimport) int __stdcall TlsFree(unsigned);
__declspec(dllimport) long __stdcall BCryptOpenAlgorithmProvider(void**, const wchar_t*, const wchar_t*, unsigned);
__declspec(dllimport) long __stdcall BCryptCreateHash(void*, void**, unsigned char*, unsigned, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptHashData(void*, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptFinishHash(void*, unsigned char*, unsigned, unsigned);
__declspec(dllimport) long __stdcall BCryptDestroyHash(void*);
__declspec(dllimport) long __stdcall BCryptCloseAlgorithmProvider(void*, unsigned);
int __cdecl atexit(void (__cdecl*)()) { return 0; }
}

namespace {

// RVAs and layouts from the installed x86 L4N 2.58.0 build. Register() checks
// the entire file's hash and entry point bytes before using these addresses.
constexpr unsigned char expectedHash[] = {
    0x9c, 0xf1, 0x9a, 0x49, 0x8c, 0x1b, 0xb2, 0x3f, 0xa0, 0xf3, 0xff, 0x8a, 0xa8, 0xdc, 0xc4, 0x22,
    0x1e, 0xdf, 0xe3, 0x72, 0x40, 0x34, 0x0b, 0xed, 0x70, 0xa9, 0xcf, 0x73, 0x86, 0x17, 0xc0, 0xbe,
};
constexpr std::uintptr_t managerRva = 0x231610;
constexpr std::uintptr_t rootRva = 0x20f500;
constexpr std::uintptr_t engineRva = 0x22d5d0;
constexpr std::uintptr_t filesystemRva = 0x22f638;
constexpr std::uintptr_t enabledRva = 0x23174c;
constexpr std::uintptr_t localClockRva = 0x238154;
constexpr std::uintptr_t playerInterfaceRva = 0x238164;
constexpr std::uintptr_t accessorRva = 0x238254;
constexpr std::uintptr_t commandFlagsRva = 0x23825c;
constexpr std::uintptr_t constructorRva = 0x10d970;
constexpr std::uintptr_t selectRva = 0xc1fb0;
constexpr unsigned maxModels = 255;
constexpr unsigned maxText = 511;
constexpr unsigned boneLimit = 128;
constexpr char usage[] = "Usage: l4nsurvivor_select \"model name or folder\"\n";

struct L4NString {
    union {
        char small[16];
        const char* heap;
    } storage;
    unsigned length;
    unsigned capacity;
};

struct NameNode {
    const NameNode* left;
    const NameNode* parent;
    const NameNode* right;
    unsigned char color;
    unsigned char isSentinel;
    L4NString directory;
    L4NString name;
};

struct ModelList {
    unsigned unused;
    const L4NString* begin;
    const L4NString* end;
    const L4NString* capacity;
    const NameNode* names;
};

struct CommandArgs {
    int count;
    int firstArgumentOffset;
    char commandLine[512];
    char argumentText[512];
    const char* values[64];
};

struct Choice {
    char directory[maxText + 1];
    char name[maxText + 1];
};

static_assert(sizeof(void*) == 4);
static_assert(sizeof(L4NString) == 24 && sizeof(NameNode) == 0x40);
static_assert(sizeof(ModelList) == 0x14 && sizeof(CommandArgs) == 0x508);

using ConsoleMessage = void (__cdecl*)(const char*, ...);
using CommandCallback = void (__cdecl*)(const CommandArgs&);
using ConstructCommand = void* (__thiscall*)(void*, const char*, CommandCallback, const char*, int, void*);
using SelectModel = void (__thiscall*)(void*, int);

unsigned char* base;
alignas(4) unsigned char consoleCommand[0x24];
Choice choices[maxModels];
bool registered;
bool incompatible;

template <typename... Args>
void Print(const char* format, Args... args) {
    void* tier0 = GetModuleHandleW(L"tier0.dll");
    const auto console = tier0 ? reinterpret_cast<ConsoleMessage>(GetProcAddress(tier0, "Msg")) : nullptr;
    if (console) {
        console("[L4N Model Select] ");
        console(format, args...);
    } else {
        OutputDebugStringA(format);
    }
}

bool ReadBytes(const void* address, void* output, ByteCount size) {
    ByteCount received = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, output, size, &received) && received == size;
}

template <typename T>
bool Read(const void* address, T& output) { return ReadBytes(address, &output, sizeof(output)); }

template <typename T>
T Global(std::uintptr_t rva) {
    T result{};
    Read(base + rva, result);
    return result;
}

bool EqualBytes(const unsigned char* first, const unsigned char* second, unsigned length) {
    for (unsigned i = 0; i < length; ++i) if (first[i] != second[i]) return false;
    return true;
}

bool Equal(const char* first, const char* second) {
    while (*first && *first == *second) { ++first; ++second; }
    return *first == *second;
}

char* Append(char* destination, const char* text) {
    while (*text) *destination++ = *text++;
    *destination = '\0';
    return destination;
}

bool ModuleMatches(void* module, const unsigned char (&expected)[32]) {
    wchar_t path[260];
    const unsigned length = GetModuleFileNameW(module, path, 260);
    if (length == 0 || length >= 260) return false;
    constexpr unsigned genericRead = 0x80000000;
    constexpr unsigned shareReadAndDelete = 5;
    constexpr unsigned openExisting = 3;
    constexpr unsigned sequentialScan = 0x08000000;
    void* file = CreateFileW(path, genericRead, shareReadAndDelete, nullptr, openExisting, sequentialScan, nullptr);
    if (file == reinterpret_cast<void*>(-1)) return false;

    void* algorithm = nullptr;
    void* hash = nullptr;
    unsigned char digest[32];
    unsigned char buffer[2048];
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, L"SHA256", nullptr, 0) >= 0 &&
              BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    while (ok) {
        unsigned bytes = 0;
        ok = ReadFile(file, buffer, sizeof(buffer), &bytes, nullptr) != 0;
        if (!ok || bytes == 0) break;
        ok = BCryptHashData(hash, buffer, bytes, 0) >= 0;
    }
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return ok && EqualBytes(digest, expected, sizeof(digest));
}

bool ValidBuild(void* module) {
    if (!ModuleMatches(module, expectedHash)) return false;
    constexpr unsigned char constructor[] = {0x55, 0x8b, 0xec, 0x8b, 0x45, 0x0c, 0x8b, 0x55, 0x18};
    constexpr unsigned char select[] = {0x55, 0x8b, 0xec, 0x6a, 0xff};
    unsigned char entry[sizeof(constructor)];
    const auto* image = static_cast<unsigned char*>(module);
    return ReadBytes(image + constructorRva, entry, sizeof(constructor)) &&
           EqualBytes(entry, constructor, sizeof(constructor)) &&
           ReadBytes(image + selectRva, entry, sizeof(select)) && EqualBytes(entry, select, sizeof(select));
}

bool CopyText(const L4NString& source, char (&out)[maxText + 1]) {
    if (source.length > maxText || source.length > source.capacity) return false;
    if (source.capacity < sizeof(source.storage.small)) {
        for (unsigned i = 0; i <= source.length; ++i) out[i] = source.storage.small[i];
    } else if (!ReadBytes(source.storage.heap, out, source.length + 1)) {
        return false;
    }
    if (out[source.length] != '\0') return false;
    for (unsigned i = 0; i < source.length; ++i) if (!out[i]) return false;
    return true;
}

unsigned ReadChoices(const ModelList& list) {
    const auto begin = reinterpret_cast<std::uintptr_t>(list.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(list.end);
    const auto capacity = reinterpret_cast<std::uintptr_t>(list.capacity);
    if (!begin || end < begin || end > capacity || (end - begin) % sizeof(L4NString) != 0) return 0;
    const unsigned count = (end - begin) / sizeof(L4NString);
    if (count == 0 || count > maxModels) return 0;
    for (unsigned i = 0; i < count; ++i) {
        L4NString entry;
        if (!Read(list.begin + i, entry) || !CopyText(entry, choices[i].directory) || !*choices[i].directory) return 0;
        Append(choices[i].name, choices[i].directory);
    }

    NameNode head;
    if (!Read(list.names, head) || head.isSentinel != 1) return 0;
    const NameNode* pending[maxModels];
    unsigned size = 1;
    unsigned visited = 0;
    pending[0] = head.parent;
    while (size != 0) {
        const NameNode* address = pending[--size];
        if (address == list.names) continue;
        NameNode node;
        char directory[maxText + 1];
        char name[maxText + 1];
        if (++visited > maxModels || !Read(address, node) || node.isSentinel ||
            !CopyText(node.directory, directory) || !CopyText(node.name, name)) return 0;
        if (*name) {
            for (unsigned i = 0; i < count; ++i) {
                if (Equal(choices[i].directory, directory)) { Append(choices[i].name, name); break; }
            }
        }
        if (size > maxModels - 2) return 0;
        pending[size++] = node.right;
        pending[size++] = node.left;
    }
    return count;
}

bool SameName(const char* first, const char* second) {
    if (Equal(first, second)) return true;
    constexpr unsigned utf8 = 65001;
    constexpr unsigned rejectInvalidUtf8 = 8;
    wchar_t left[maxText + 1];
    wchar_t right[maxText + 1];
    const int leftCount = MultiByteToWideChar(utf8, rejectInvalidUtf8, first, -1, left, maxText + 1);
    int rightCount = MultiByteToWideChar(utf8, rejectInvalidUtf8, second, -1, right, maxText + 1);
    if (rightCount == 0) rightCount = MultiByteToWideChar(0, 0, second, -1, right, maxText + 1);
    return leftCount > 1 && rightCount > 1 && CompareStringOrdinal(left, leftCount - 1, right, rightCount - 1, 1) == 2;
}

unsigned FindChoices(const char* wanted, unsigned count, unsigned (&matches)[maxModels]) {
    unsigned found = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (Equal(choices[i].directory, wanted)) { matches[0] = i; return 1; }
        if (SameName(choices[i].directory, wanted) || SameName(choices[i].name, wanted)) matches[found++] = i;
    }
    return found;
}

bool ValidDirectory(const char* directory) {
    if (!*directory || Equal(directory, ".") || Equal(directory, "..")) return false;
    for (; *directory; ++directory) {
        if (*directory == '/' || *directory == '\\' || *directory == ':' || *directory == '\r' || *directory == '\n') return false;
    }
    return true;
}

struct ReadOnlyGameFiles {
    const void* files;
    int (__thiscall* read)(const void*, void*, int, void*);
    void* (__thiscall* open)(const void*, const char*, const char*, const char*);
    void (__thiscall* close)(const void*, void*);

    int ReadPrefix(const char* path, void* buffer, int size) const {
        const auto handle = open(files, path, "rb", "GAME");
        if (!handle) return -1;
        const int result = read(files, buffer, size, handle);
        close(files, handle);
        return result;
    }
};

bool ResolveGameFiles(ReadOnlyGameFiles& result) {
    const auto* fs = Global<unsigned char*>(filesystemRva);
    if (!fs) return false;
    // IFileSystem in this build uses an IBaseFileSystem subobject at +4.
    const auto* files = fs + sizeof(void*);
    void** table = nullptr;
    void* methods[4];
    if (!Read(files, table) || !Read(table, methods) || !methods[0] || !methods[2] || !methods[3]) return false;
    result = {files, reinterpret_cast<decltype(result.read)>(methods[0]),
              reinterpret_cast<decltype(result.open)>(methods[2]), reinterpret_cast<decltype(result.close)>(methods[3])};
    return true;
}

struct StudioHeaderPrefix {
    unsigned magic;
    unsigned version;
    unsigned checksum;
    char name[64];
    unsigned char unused[80];
    unsigned bones;
};
static_assert(sizeof(StudioHeaderPrefix) == 160);
constexpr unsigned idst = 0x54534449;

#include "L4NS255Bridge.inc"

bool CheckModelBones(const Choice& choice) {
    char root[maxText + 1];
    ReadOnlyGameFiles files{};
    if (!CopyText(Global<L4NString>(rootRva), root) || !Equal(root, "models/l4n/s/") ||
        !ValidDirectory(choice.directory) || !ResolveGameFiles(files)) {
        Print("Could not check the mounted model files. Selection skipped.\n");
        return false;
    }

    constexpr const char* survivorFiles[] = {
        "namvet", "teenangst", "biker", "manager", "gambler", "producer", "coach", "mechanic",
    };
    char path[sizeof("models/l4n/s/") + maxText + 32];
    char* stem = Append(Append(Append(path, root), choice.directory), "/survivor_");
    bool checked = false;
    for (const char* survivor : survivorFiles) {
        Append(Append(stem, survivor), ".mdl");
        StudioHeaderPrefix header;
        const int size = files.ReadPrefix(path, &header, sizeof(header));
        if (size == -1) continue;
        if (size != sizeof(header) || header.magic != idst || header.version != 49 || !header.bones) {
            Print("Unrecognized MDL header in %s. Selection skipped.\n", path);
            return false;
        }
        if (header.bones > boneLimit) {
            Print("This test build skips %s (%u bones).\n", path, header.bones);
            return false;
        }
        checked = true;
    }
    if (!checked) Print("No mounted MDL files found for %s.\n", choice.directory);
    return checked;
}

bool HasLocalPlayer() {
    void* engine = Global<void*>(engineRva);
    if (!engine || !Global<void*>(localClockRva) || !Global<void*>(playerInterfaceRva)) return false;
    void** table = nullptr;
    void* method = nullptr;
    if (!Read(engine, table) || !table || !Read(table + 0x30 / sizeof(void*), method) || !method) return false;
    using LocalPlayerIndex = int (__thiscall*)(void*);
    const int index = reinterpret_cast<LocalPlayerIndex>(method)(engine);
    return index > 0 && index <= 64;
}

void __cdecl Select(const CommandArgs& args) {
    if (args.count != 1 && (args.count != 2 || !args.values[1] || !*args.values[1])) {
        Print(usage);
        return;
    }
    const unsigned count = ReadChoices(Global<ModelList>(managerRva));
    if (!count) {
        Print("No usable L4NS list yet. Enable L4NS and enter a map.\n");
        return;
    }
    if (args.count == 1) {
        Print(usage);
        for (unsigned i = 0; i < count; ++i) Print("%s [%s]\n", choices[i].name, choices[i].directory);
        return;
    }

    const char* wanted = args.values[1];
    unsigned matches[maxModels];
    const unsigned matchCount = FindChoices(wanted, count, matches);
    if (matchCount == 0) {
        Print("Model not found. Run l4nsurvivor_select without arguments to list mounted names.\n");
        return;
    }
    if (matchCount > 1) {
        Print("More than one model matches. Use the exact folder name.\n");
        for (unsigned i = 0; i < matchCount; ++i) {
            const Choice& choice = choices[matches[i]];
            Print("%s [%s]\n", choice.name, choice.directory);
        }
        return;
    }

    const auto* enabled = Global<const unsigned char*>(enabledRva);
    int setting = 0;
    if (!enabled || !Read(enabled + 0x30, setting) || setting == 0 || !HasLocalPlayer()) {
        Print("Enter a map as a player with L4NS enabled before selecting a model.\n");
        return;
    }
    const unsigned index = matches[0];
    const Choice& choice = choices[index];
    if (!CheckModelBones(choice)) return;
    if (Equal(choice.directory, pairedDirectory)) {
        if (const char* why = ExtendedModelBlocker()) {
            Print("Milltina selection skipped (%s).\n", why);
            return;
        }
    }

    const auto select = reinterpret_cast<SelectModel>(base + selectRva);
    auto* manager = base + managerRva;
    select(manager, static_cast<int>(index));
    unsigned char current = 0;
    if (!Read(manager + 0x58, current) || current != index) {
        Print("L4N deferred the selection. Wait briefly and try again.\n");
        return;
    }
    Print("Selected %s [%s] for the local player.\n", choice.name, choice.directory);
}

void Register() {
    if (registered || incompatible) return;
    void* module = GetModuleHandleW(L"left4neko.dll");
    if (!module) return;
    if (!base) {
        if (!ValidBuild(module)) {
            incompatible = true;
            Print("Unsupported left4neko.dll build. The command was not installed.\n");
            return;
        }
        base = static_cast<unsigned char*>(module);
    }
    const auto construct = reinterpret_cast<ConstructCommand>(base + constructorRva);
    // A native ConCommand made before the accessor exists joins L4N's pending
    // list. ConVar_Register later assigns flags and registers the whole list.
    const int flags = Global<void*>(accessorRva) ? Global<int>(commandFlagsRva) : 0;
    construct(consoleCommand, "l4nsurvivor_select", Select,
              "Select an installed L4NS model by name for the local player.", flags, nullptr);
    registered = true;
}

struct SelectorPlugin final : IL4NPlugin {
    static void operator delete(void*) noexcept {}
    const char* GetName() override { return "L4N Model Select"; }
    const char* GetVersion() override { return "1.0"; }
    void OnGameLaunch() override {
        Register();
        if (registered) Print("Run l4nsurvivor_select to list models.\n");
        if (registered) Print("L4NS255 bridge %s.\n", bridgeInstalled ? "installed" : "inactive");
    }
    void OnD3DDeviceCreated(void*, bool) override { Register(); }
};

}  // namespace

extern "C" __declspec(dllexport) IL4NPlugin* GetL4NPluginInstance() {
    static SelectorPlugin plugin;
#ifndef L4N_MODEL_SELECT_TEST
    Register();
    InstallModelBridge();
#endif
    return &plugin;
}
