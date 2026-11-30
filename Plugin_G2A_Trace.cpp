// zFirstPerson — focused G2A first-person camera diagnostics.
// Press ']' to start/stop tracing. Repeated calls are aggregated in memory.

#include <cstdio>
#include <cstring>
#include <cstdarg>

namespace GOTHIC_ENGINE {

static bool g_firstPersonPluginEnabled = true;
static bool g_cameraTraceEnabled = false;
static bool g_cameraTraceSnapshotValid = false;
static char g_cameraTracePath[MAX_PATH] = {};

struct TransformSample {
    int valid;
    float px, py, pz;
    float ax, ay, az;
};

struct CameraTraceState {
    Gothic_II_Addon::zCAICamera* camera;
    void* cameraVob;
    void* target;
    int firstPerson;
    char camMode[64];
    int camChanges;
    int rotate;
    int translate;
    int collision;
};

struct CameraTraceAggregate {
    bool active;
    const char* name;
    unsigned long long calls;
    ULONGLONG startedAt;
    CameraTraceState before;
    CameraTraceState after;
    TransformSample firstTransform;
    TransformSample lastTransform;
};

struct CameraTraceCounters {
    unsigned long long firstPerson;
    unsigned long long normal;
    unsigned long long checkKeys;
    unsigned long long doAI;
};

static CameraTraceState g_lastState = {};
static CameraTraceAggregate g_firstPersonAggregate = {};
static CameraTraceAggregate g_normalAggregate = {};
static CameraTraceAggregate g_doAIAggregate = {};
static CameraTraceCounters g_calls = {};

static void CameraTraceLog(const char* format, ...);

static TransformSample ReadTransform(void* vobPointer) {
    TransformSample sample = {};
    if (!vobPointer) return sample;

    Gothic_II_Addon::zCVob* vob =
        static_cast<Gothic_II_Addon::zCVob*>(vobPointer);
    const Gothic_II_Addon::zMAT4& transform = vob->trafoObjToWorld;
    const Gothic_II_Addon::zVEC3 position = transform.GetTranslation();
    const Gothic_II_Addon::zVEC3 at = transform.GetAtVector();

    sample.valid = 1;
    sample.px = position[VX];
    sample.py = position[VY];
    sample.pz = position[VZ];
    sample.ax = at[VX];
    sample.ay = at[VY];
    sample.az = at[VZ];
    return sample;
}

static CameraTraceState ReadCameraTraceState(
    Gothic_II_Addon::zCAICamera* camera = nullptr) {
    CameraTraceState state = {};
    state.camera = camera ? camera : Gothic_II_Addon::zCAICamera::GetCurrent();
    if (!state.camera) return state;

    state.cameraVob = state.camera->camVob;
    state.target = state.camera->target;
    state.firstPerson = state.camera->firstPerson;
    strncpy_s(
        state.camMode,
        sizeof(state.camMode),
        state.camera->curcammode.ToChar(),
        _TRUNCATE);
    state.camChanges = Gothic_II_Addon::zCAICamera::bCamChanges;
    state.rotate = state.camera->rotate;
    state.translate = state.camera->translate;
    state.collision = state.camera->collision;
    return state;
}

static bool SameState(
    const CameraTraceState& a,
    const CameraTraceState& b) {
    return a.camera == b.camera &&
        a.cameraVob == b.cameraVob &&
        a.target == b.target &&
        a.firstPerson == b.firstPerson &&
        strcmp(a.camMode, b.camMode) == 0 &&
        a.camChanges == b.camChanges &&
        a.rotate == b.rotate &&
        a.translate == b.translate &&
        a.collision == b.collision;
}

static void LogTransformPair(
    const TransformSample& first,
    const TransformSample& last) {
    if (!first.valid || !last.valid) {
        CameraTraceLog("transform=<unavailable>");
        return;
    }
    CameraTraceLog(
        "cameraTransform firstPos=%.2f,%.2f,%.2f firstAt=%.3f,%.3f,%.3f "
        "lastPos=%.2f,%.2f,%.2f lastAt=%.3f,%.3f,%.3f",
        first.px, first.py, first.pz, first.ax, first.ay, first.az,
        last.px, last.py, last.pz, last.ax, last.ay, last.az);
}

static void LogCameraTraceState(const char* reason, bool force = false) {
    const CameraTraceState state = ReadCameraTraceState();
    if (!force && g_cameraTraceSnapshotValid &&
        SameState(state, g_lastState))
        return;

    const TransformSample transform = ReadTransform(state.cameraVob);
    CameraTraceLog(
        "%s | camera=%p camVob=%p target=%p firstPerson=%d curcammode=%s "
        "bCamChanges=%d rotate=%d translate=%d collision=%d "
        "camPos=%.2f,%.2f,%.2f camAt=%.3f,%.3f,%.3f",
        reason,
        state.camera,
        state.cameraVob,
        state.target,
        state.firstPerson,
        state.camMode,
        state.camChanges,
        state.rotate,
        state.translate,
        state.collision,
        transform.valid ? transform.px : 0.0f,
        transform.valid ? transform.py : 0.0f,
        transform.valid ? transform.pz : 0.0f,
        transform.valid ? transform.ax : 0.0f,
        transform.valid ? transform.ay : 0.0f,
        transform.valid ? transform.az : 0.0f);

    g_lastState = state;
    g_cameraTraceSnapshotValid = true;
}

static void FlushAggregate(CameraTraceAggregate& aggregate) {
    if (!aggregate.active) return;

    const ULONGLONG elapsed = GetTickCount64() - aggregate.startedAt;
    CameraTraceLog(
        "AGG %s calls=%llu span=%llums camera=%p camVob=%p target=%p "
        "before(fp=%d,mode=%s,bCamChanges=%d) "
        "after(fp=%d,mode=%s,bCamChanges=%d)",
        aggregate.name,
        aggregate.calls,
        elapsed,
        aggregate.before.camera,
        aggregate.before.cameraVob,
        aggregate.before.target,
        aggregate.before.firstPerson,
        aggregate.before.camMode,
        aggregate.before.camChanges,
        aggregate.after.firstPerson,
        aggregate.after.camMode,
        aggregate.after.camChanges);
    LogTransformPair(
        aggregate.firstTransform,
        aggregate.lastTransform);
    aggregate = {};
}

static void AccumulateCall(
    CameraTraceAggregate& aggregate,
    const char* name,
    const CameraTraceState& before,
    const CameraTraceState& after) {
    if (!g_cameraTraceEnabled) return;

    const bool sameSeries =
        aggregate.active &&
        SameState(aggregate.before, before) &&
        SameState(aggregate.after, after);

    if (aggregate.active && !sameSeries)
        FlushAggregate(aggregate);

    if (!aggregate.active) {
        aggregate.active = true;
        aggregate.name = name;
        aggregate.startedAt = GetTickCount64();
        aggregate.before = before;
        aggregate.after = after;
        aggregate.firstTransform = ReadTransform(after.cameraVob);
    }

    ++aggregate.calls;
    aggregate.lastTransform = ReadTransform(after.cameraVob);
}

static void ResetCameraTrace() {
    g_cameraTraceSnapshotValid = false;
    g_lastState = {};
    g_firstPersonAggregate = {};
    g_normalAggregate = {};
    g_doAIAggregate = {};
    g_calls = {};
}

static void FlushCameraTrace() {
    FlushAggregate(g_firstPersonAggregate);
    FlushAggregate(g_normalAggregate);
    FlushAggregate(g_doAIAggregate);
    CameraTraceLog(
        "SUMMARY AI_FirstPerson=%llu AI_Normal=%llu CheckKeys=%llu "
        "zCAICamera::DoAI=%llu",
        g_calls.firstPerson,
        g_calls.normal,
        g_calls.checkKeys,
        g_calls.doAI);
}

static void InitializeCameraTracePath() {
    HMODULE module = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(&InitializeCameraTracePath),
        &module);

    char modulePath[MAX_PATH] = {};
    if (!module || GetModuleFileNameA(module, modulePath, MAX_PATH) == 0) {
        GetCurrentDirectoryA(MAX_PATH, modulePath);
    } else {
        char* separator = strrchr(modulePath, '\\');
        if (separator) *separator = '\0';
    }

    _snprintf_s(
        g_cameraTracePath,
        sizeof(g_cameraTracePath),
        _TRUNCATE,
        "%s\\zFirstPerson_CameraTrace.log",
        modulePath);

    HANDLE file = CreateFileA(
        g_cameraTracePath,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

static void CameraTraceLog(const char* format, ...) {
    if (g_cameraTracePath[0] == '\0') return;

    char message[1800] = {};
    va_list arguments;
    va_start(arguments, format);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, arguments);
    va_end(arguments);

    SYSTEMTIME time = {};
    GetLocalTime(&time);

    char line[2048] = {};
    _snprintf_s(
        line, sizeof(line), _TRUNCATE,
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] %s\r\n",
        time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond,
        time.wMilliseconds, message);

    HANDLE file = CreateFileA(
        g_cameraTracePath,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
    CloseHandle(file);
}

using CameraVoidHook = void(__fastcall*)(
    Gothic_II_Addon::zCAICamera*, void*);
using CameraDoAIHook = void(__fastcall*)(
    Gothic_II_Addon::zCAICamera*, void*,
    Gothic_II_Addon::zCVob*, int&);

static CInvoke<CameraVoidHook>* g_hookAIFirstPerson = nullptr;
static CInvoke<CameraVoidHook>* g_hookAINormal = nullptr;
static CInvoke<CameraVoidHook>* g_hookCheckKeys = nullptr;
static CInvoke<CameraDoAIHook>* g_hookCameraDoAI = nullptr;

static void* ResolveG2AAddress(uintptr_t address) {
    unsigned char* module =
        reinterpret_cast<unsigned char*>(GetModuleHandleA(nullptr));
    if (!module || address < 0x00400000u) return nullptr;
    return module + (address - 0x00400000u);
}

template <typename T>
static bool InstallTraceHook(
    CInvoke<T>*& hook,
    uintptr_t address,
    T detour,
    const char* name) {
    if (hook) return true;
    void* entry = ResolveG2AAddress(address);
    if (!entry) {
        CameraTraceLog("HOOK FAILED %s: address resolution", name);
        return false;
    }

    hook = new CInvoke<T>(entry, detour, IVK_NORMAL);
    if (!CCallBack::IsHooked(
        const_cast<THookInfo&>(hook->GetHookInfo()))) {
        delete hook;
        hook = nullptr;
        CameraTraceLog("HOOK FAILED %s: attach at %p", name, entry);
        return false;
    }
    return true;
}

static void __fastcall Hooked_AIFirstPerson(
    Gothic_II_Addon::zCAICamera* self, void* edx) {
    const CameraTraceState before = ReadCameraTraceState(self);
    static_cast<CameraVoidHook>(*g_hookAIFirstPerson)(self, edx);
    const CameraTraceState after = ReadCameraTraceState(self);

    if (g_cameraTraceEnabled) {
        ++g_calls.firstPerson;
        AccumulateCall(g_firstPersonAggregate, "AI_FirstPerson", before, after);
        LogCameraTraceState("STATE after AI_FirstPerson");
    }
}

static void __fastcall Hooked_AINormal(
    Gothic_II_Addon::zCAICamera* self, void* edx) {
    const CameraTraceState before = ReadCameraTraceState(self);
    static_cast<CameraVoidHook>(*g_hookAINormal)(self, edx);
    const CameraTraceState after = ReadCameraTraceState(self);

    if (g_cameraTraceEnabled) {
        ++g_calls.normal;
        AccumulateCall(g_normalAggregate, "AI_Normal", before, after);
        LogCameraTraceState("STATE after AI_Normal");
    }
}

static void __fastcall Hooked_CheckKeys(
    Gothic_II_Addon::zCAICamera* self, void* edx) {
    static_cast<CameraVoidHook>(*g_hookCheckKeys)(self, edx);
    if (g_cameraTraceEnabled) {
        ++g_calls.checkKeys;
        LogCameraTraceState("STATE after CheckKeys");
    }
}

static void __fastcall Hooked_CameraDoAI(
    Gothic_II_Addon::zCAICamera* self,
    void* edx,
    Gothic_II_Addon::zCVob* hostVob,
    int& state) {
    const CameraTraceState before = ReadCameraTraceState(self);
    static_cast<CameraDoAIHook>(*g_hookCameraDoAI)(
        self, edx, hostVob, state);

    if (g_cameraTraceEnabled) {
        const CameraTraceState after = ReadCameraTraceState(self);
        ++g_calls.doAI;
        AccumulateCall(g_doAIAggregate, "zCAICamera::DoAI", before, after);
        LogCameraTraceState("STATE after camera DoAI");
    }
}

static void InstallCameraTraceHooks() {
    InstallTraceHook(
        g_hookAIFirstPerson, 0x004A40E0,
        static_cast<CameraVoidHook>(&Hooked_AIFirstPerson),
        "AI_FirstPerson");
    InstallTraceHook(
        g_hookAINormal, 0x004A4370,
        static_cast<CameraVoidHook>(&Hooked_AINormal),
        "AI_Normal");
    InstallTraceHook(
        g_hookCheckKeys, 0x004A45C0,
        static_cast<CameraVoidHook>(&Hooked_CheckKeys),
        "CheckKeys");
    InstallTraceHook(
        g_hookCameraDoAI, 0x004A4FB0,
        static_cast<CameraDoAIHook>(&Hooked_CameraDoAI),
        "zCAICamera::DoAI");
}

static void RemoveCameraTraceHooks() {
    if (g_hookCameraDoAI) {
        g_hookCameraDoAI->Detach();
        delete g_hookCameraDoAI;
        g_hookCameraDoAI = nullptr;
    }
    if (g_hookCheckKeys) {
        g_hookCheckKeys->Detach();
        delete g_hookCheckKeys;
        g_hookCheckKeys = nullptr;
    }
    if (g_hookAINormal) {
        g_hookAINormal->Detach();
        delete g_hookAINormal;
        g_hookAINormal = nullptr;
    }
    if (g_hookAIFirstPerson) {
        g_hookAIFirstPerson->Detach();
        delete g_hookAIFirstPerson;
        g_hookAIFirstPerson = nullptr;
    }
}

void Game_Entry() {}

int Change_FirstPersonPluginEnabled(zCOptionEntry& entry) {
    g_firstPersonPluginEnabled = entry.varValueTemp.ToInt32() != 0;
    return 0;
}

void Game_Init() {
    InitializeCameraTracePath();
    InstallCameraTraceHooks();

    if (!zoptions) return;
    zoptions->InsertChangeHandler(
        "zFirstPerson", "Enabled", Change_FirstPersonPluginEnabled);
    g_firstPersonPluginEnabled =
        zoptions->ReadInt("zFirstPerson", "Enabled", 1) != 0;
}

void Game_Exit() {
    if (g_cameraTraceEnabled) {
        LogCameraTraceState("FINAL STATE", true);
        FlushCameraTrace();
        CameraTraceLog("=== TRACE STOPPED: plugin exit ===");
        g_cameraTraceEnabled = false;
    }
    RemoveCameraTraceHooks();
}

void Game_PreLoop() {}

void Game_Loop() {
    if (!g_firstPersonPluginEnabled || !Gothic_II_Addon::zinput) return;

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_RBRACKET)) {
        g_cameraTraceEnabled = !g_cameraTraceEnabled;
        if (g_cameraTraceEnabled) {
            // Start every capture with a clean file; never carry old trace data forward.
            InitializeCameraTracePath();
            ResetCameraTrace();
            CameraTraceLog("=== TRACE STARTED ===");
            LogCameraTraceState("INITIAL STATE", true);
        } else {
            LogCameraTraceState("FINAL STATE", true);
            FlushCameraTrace();
            CameraTraceLog("=== TRACE STOPPED ===");
        }
        return;
    }

    if (!g_cameraTraceEnabled) return;

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_F))
        CameraTraceLog("INPUT F toggled");

    LogCameraTraceState("STATE changed");
}

void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}

void LoadBegin() {}
void LoadEnd() {}

void Game_LoadBegin_NewGame() { LoadBegin(); }
void Game_LoadEnd_NewGame() { LoadEnd(); }
void Game_LoadBegin_SaveGame() { LoadBegin(); }
void Game_LoadEnd_SaveGame() { LoadEnd(); }
void Game_LoadBegin_ChangeLevel() { LoadBegin(); }
void Game_LoadEnd_ChangeLevel() { LoadEnd(); }
void Game_LoadBegin_Trigger() {}
void Game_LoadEnd_Trigger() {}

void Game_Pause() {}
void Game_Unpause() {}
void Game_DefineExternals() {}
void Game_ApplyOptions() {}

#define AppDefault True
CApplication* lpApplication = !CHECK_THIS_ENGINE ? Null :
    CApplication::CreateRefApplication(
        Enabled(AppDefault) Game_Entry,
        Enabled(AppDefault) Game_Init,
        Enabled(AppDefault) Game_Exit,
        Enabled(AppDefault) Game_PreLoop,
        Enabled(AppDefault) Game_Loop,
        Enabled(AppDefault) Game_PostLoop,
        Enabled(AppDefault) Game_MenuLoop,
        Enabled(AppDefault) Game_SaveBegin,
        Enabled(AppDefault) Game_SaveEnd,
        Enabled(AppDefault) Game_LoadBegin_NewGame,
        Enabled(AppDefault) Game_LoadEnd_NewGame,
        Enabled(AppDefault) Game_LoadBegin_SaveGame,
        Enabled(AppDefault) Game_LoadEnd_SaveGame,
        Enabled(AppDefault) Game_LoadBegin_ChangeLevel,
        Enabled(AppDefault) Game_LoadEnd_ChangeLevel,
        Enabled(AppDefault) Game_LoadBegin_Trigger,
        Enabled(AppDefault) Game_LoadEnd_Trigger,
        Enabled(AppDefault) Game_Pause,
        Enabled(AppDefault) Game_Unpause,
        Enabled(AppDefault) Game_DefineExternals,
        Enabled(AppDefault) Game_ApplyOptions
    );

} // namespace GOTHIC_ENGINE
