// zFirstPerson — G2A camera-state diagnostic logger.
// Press ']' to start/stop logging. The log is written beside the plugin DLL.

#include <cstdio>
#include <cstring>
#include <cstdarg>

namespace GOTHIC_ENGINE {

static bool g_firstPersonPluginEnabled = true;
static bool g_cameraTraceEnabled = false;
static bool g_cameraTraceSnapshotValid = false;
static char g_cameraTracePath[MAX_PATH] = {};

struct CameraTraceSnapshot {
    Gothic_II_Addon::zCAICamera* camera;
    char currentMode[64];
    char previousSystem[64];
    int firstPerson;
    int sysChanged;
    int rotate;
    int translate;
    int collision;
    int playerIsMovable;
    int followIdealPos;
    int inCutsceneMode;
    int camChangesAllowed;
    void* cameraVob;
    void* targetVob;
};

static CameraTraceSnapshot g_cameraTraceLast = {};

static void CameraTraceLog(const char* format, ...);

struct CameraTraceCallCounters {
    unsigned long long firstPerson = 0;
    unsigned long long normal = 0;
    unsigned long long checkKeys = 0;
    unsigned long long changeBySituation = 0;
};
static CameraTraceCallCounters g_cameraTraceCalls = {};

static void ResetCameraTraceCallCounters() {
    g_cameraTraceCalls = {};
}

static void LogCameraTraceCallSummary() {
    CameraTraceLog(
        "CALL SUMMARY | AI_FirstPerson=%llu AI_Normal=%llu CheckKeys=%llu ChangeCamModeBySituation=%llu",
        g_cameraTraceCalls.firstPerson,
        g_cameraTraceCalls.normal,
        g_cameraTraceCalls.checkKeys,
        g_cameraTraceCalls.changeBySituation);
}


static void CopyTraceString(char* destination, size_t capacity, const char* source) {
    if (!source) source = "";
    strncpy_s(destination, capacity, source, _TRUNCATE);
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
        line,
        sizeof(line),
        _TRUNCATE,
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] %s\r\n",
        time.wYear,
        time.wMonth,
        time.wDay,
        time.wHour,
        time.wMinute,
        time.wSecond,
        time.wMilliseconds,
        message);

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

static CameraTraceSnapshot ReadCameraTraceSnapshot() {
    CameraTraceSnapshot state = {};
    state.camera = Gothic_II_Addon::zCAICamera::GetCurrent();

    if (!state.camera) {
        CopyTraceString(state.currentMode, sizeof(state.currentMode), "<no current camera>");
        return state;
    }

    Gothic_II_Addon::zCAICamera* camera = state.camera;
    CopyTraceString(state.currentMode, sizeof(state.currentMode), camera->curcammode.ToChar());
    CopyTraceString(state.previousSystem, sizeof(state.previousSystem), camera->oldCamSys.ToChar());

    state.firstPerson = camera->firstPerson;
    state.sysChanged = camera->sysChanged;
    state.rotate = camera->rotate;
    state.translate = camera->translate;
    state.collision = camera->collision;
    state.playerIsMovable = camera->playerIsMovable;
    state.followIdealPos = camera->followIdealPos;
    state.inCutsceneMode = camera->inCutsceneMode;
    state.camChangesAllowed = Gothic_II_Addon::zCAICamera::bCamChanges;
    state.cameraVob = camera->camVob;
    state.targetVob = camera->target;
    return state;
}

static void LogCameraTraceSnapshot(const char* reason) {
    const CameraTraceSnapshot state = ReadCameraTraceSnapshot();
    const CameraTraceSnapshot& old = g_cameraTraceLast;

    const bool changed =
        !g_cameraTraceSnapshotValid ||
        state.camera != old.camera ||
        strcmp(state.currentMode, old.currentMode) != 0 ||
        strcmp(state.previousSystem, old.previousSystem) != 0 ||
        state.firstPerson != old.firstPerson ||
        state.sysChanged != old.sysChanged ||
        state.rotate != old.rotate ||
        state.translate != old.translate ||
        state.collision != old.collision ||
        state.playerIsMovable != old.playerIsMovable ||
        state.followIdealPos != old.followIdealPos ||
        state.inCutsceneMode != old.inCutsceneMode ||
        state.camChangesAllowed != old.camChangesAllowed ||
        state.cameraVob != old.cameraVob ||
        state.targetVob != old.targetVob;

    if (changed) {
        CameraTraceLog(
            "%s | camera=%p mode='%s' oldCamSys='%s' firstPerson=%d "
            "sysChanged=%d bCamChanges=%d rotate=%d translate=%d collision=%d "
            "playerIsMovable=%d followIdealPos=%d cutscene=%d camVob=%p target=%p",
            reason,
            state.camera,
            state.currentMode,
            state.previousSystem,
            state.firstPerson,
            state.sysChanged,
            state.camChangesAllowed,
            state.rotate,
            state.translate,
            state.collision,
            state.playerIsMovable,
            state.followIdealPos,
            state.inCutsceneMode,
            state.cameraVob,
            state.targetVob);
    }

    g_cameraTraceLast = state;
    g_cameraTraceSnapshotValid = true;
}


using CameraConsoleHook = int(__fastcall*)(Gothic_II_Addon::zCAICamera*, void*, const Gothic_II_Addon::zSTRING&, Gothic_II_Addon::zSTRING&);
using CameraVoidHook = void(__fastcall*)(Gothic_II_Addon::zCAICamera*, void*);
using HumanVoidHook = void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*);
using HumanMobHook = void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*, Gothic_II_Addon::oCMobInter*);
using HumanChangeCamModeHook = void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*, const Gothic_II_Addon::zSTRING&);
using HumanSetCamModeHook = void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*, const Gothic_II_Addon::zSTRING&, int);

static CInvoke<CameraConsoleHook>* g_hookConsoleEval = nullptr;
static CInvoke<CameraVoidHook>* g_hookAIFirstPerson = nullptr;
static CInvoke<CameraVoidHook>* g_hookAINormal = nullptr;
static CInvoke<CameraVoidHook>* g_hookCheckKeys = nullptr;
static CInvoke<HumanVoidHook>* g_hookChangeCamBySituation = nullptr;
static CInvoke<HumanMobHook>* g_hookSetCamModeMob = nullptr;
static CInvoke<HumanChangeCamModeHook>* g_hookChangeCamMode = nullptr;
static CInvoke<HumanSetCamModeHook>* g_hookHumanSetCamMode = nullptr;

static void* ResolveG2AAddress(uintptr_t address) {
    unsigned char* module = reinterpret_cast<unsigned char*>(GetModuleHandleA(nullptr));
    if (!module || address < 0x00400000u) return nullptr;
    return module + (address - 0x00400000u);
}
template <typename T>
static bool InstallTraceHook(CInvoke<T>*& hook, uintptr_t address, T detour, const char* name) {
    if (hook) return true;
    void* entry = ResolveG2AAddress(address);
    if (!entry) { CameraTraceLog("HOOK INSTALL FAILED: %s address resolution failed", name); return false; }
    hook = new CInvoke<T>(entry, detour, IVK_NORMAL);
    if (!CCallBack::IsHooked(const_cast<THookInfo&>(hook->GetHookInfo()))) {
        delete hook; hook = nullptr;
        CameraTraceLog("HOOK INSTALL FAILED: %s CInvoke attach failed at %p", name, entry);
        return false;
    }
    CameraTraceLog("HOOK INSTALLED: %s at %p", name, entry);
    return true;
}
static void LogHumanCameraState(const char* event, Gothic_II_Addon::oCAIHuman* human) {
    static Gothic_II_Addon::oCAIHuman* lastHuman = nullptr;
    static Gothic_II_Addon::zCAICamera* lastCamera = nullptr;
    static int lastFallback = -1;
    if (!g_cameraTraceEnabled || !human) return;
    const int fallback = human->thirdPersonFallback;
    if (human != lastHuman || human->aiCam != lastCamera || fallback != lastFallback) {
        CameraTraceLog("%s | human=%p aiCam=%p thirdPersonFallback=%d", event, human, human->aiCam, fallback);
        lastHuman = human; lastCamera = human->aiCam; lastFallback = fallback;
    }
}
static int __fastcall Hooked_ConsoleEval(Gothic_II_Addon::zCAICamera* self, void* edx, const Gothic_II_Addon::zSTRING& command, Gothic_II_Addon::zSTRING& result) {
    if (g_cameraTraceEnabled) CameraTraceLog("CALL Console_EvalFunc command='%s' camera=%p", command.ToChar(), self);
    const int handled = static_cast<CameraConsoleHook>(*g_hookConsoleEval)(self, edx, command, result);
    if (g_cameraTraceEnabled) {
        CameraTraceLog("RETURN Console_EvalFunc handled=%d result='%s' bCamChanges=%d", handled, result.ToChar(), Gothic_II_Addon::zCAICamera::bCamChanges);
        LogCameraTraceSnapshot("AFTER Console_EvalFunc");
    }
    return handled;
}
static void __fastcall Hooked_AIFirstPerson(Gothic_II_Addon::zCAICamera* self, void* edx) {
    if (g_cameraTraceEnabled) ++g_cameraTraceCalls.firstPerson;
    static_cast<CameraVoidHook>(*g_hookAIFirstPerson)(self, edx);
    if (g_cameraTraceEnabled) LogCameraTraceSnapshot("AFTER AI_FirstPerson");
}
static void __fastcall Hooked_AINormal(Gothic_II_Addon::zCAICamera* self, void* edx) {
    if (g_cameraTraceEnabled) ++g_cameraTraceCalls.normal;
    static_cast<CameraVoidHook>(*g_hookAINormal)(self, edx);
    if (g_cameraTraceEnabled) LogCameraTraceSnapshot("AFTER AI_Normal");
}
static void __fastcall Hooked_CheckKeys(Gothic_II_Addon::zCAICamera* self, void* edx) {
    if (g_cameraTraceEnabled) ++g_cameraTraceCalls.checkKeys;
    static_cast<CameraVoidHook>(*g_hookCheckKeys)(self, edx);
    if (g_cameraTraceEnabled) LogCameraTraceSnapshot("AFTER CheckKeys");
}
static void __fastcall Hooked_ChangeCamBySituation(Gothic_II_Addon::oCAIHuman* self, void* edx) {
    if (g_cameraTraceEnabled) ++g_cameraTraceCalls.changeBySituation;
    static_cast<HumanVoidHook>(*g_hookChangeCamBySituation)(self, edx);
    if (g_cameraTraceEnabled) { LogHumanCameraState("HUMAN STATE after ChangeCamModeBySituation", self); LogCameraTraceSnapshot("AFTER ChangeCamModeBySituation"); }
}
static void __fastcall Hooked_SetCamModeMob(Gothic_II_Addon::oCAIHuman* self, void* edx, Gothic_II_Addon::oCMobInter* mob) {
    if (g_cameraTraceEnabled) CameraTraceLog("CALL SetCamModeMob human=%p mob=%p", self, mob);
    static_cast<HumanMobHook>(*g_hookSetCamModeMob)(self, edx, mob);
    if (g_cameraTraceEnabled) { LogHumanCameraState("AFTER SetCamModeMob", self); LogCameraTraceSnapshot("AFTER SetCamModeMob"); }
}
static void __fastcall Hooked_HumanChangeCamMode(Gothic_II_Addon::oCAIHuman* self, void* edx, const Gothic_II_Addon::zSTRING& mode) {
    if (g_cameraTraceEnabled) CameraTraceLog("CALL oCAIHuman::ChangeCamMode mode='%s' human=%p", mode.ToChar(), self);
    static_cast<HumanChangeCamModeHook>(*g_hookChangeCamMode)(self, edx, mode);
    if (g_cameraTraceEnabled) { LogHumanCameraState("AFTER oCAIHuman::ChangeCamMode", self); LogCameraTraceSnapshot("AFTER oCAIHuman::ChangeCamMode"); }
}
static void __fastcall Hooked_HumanSetCamMode(Gothic_II_Addon::oCAIHuman* self, void* edx, const Gothic_II_Addon::zSTRING& mode, int force) {
    if (g_cameraTraceEnabled) CameraTraceLog("CALL oCAIHuman::SetCamMode mode='%s' force=%d human=%p", mode.ToChar(), force, self);
    static_cast<HumanSetCamModeHook>(*g_hookHumanSetCamMode)(self, edx, mode, force);
    if (g_cameraTraceEnabled) { LogHumanCameraState("AFTER oCAIHuman::SetCamMode", self); LogCameraTraceSnapshot("AFTER oCAIHuman::SetCamMode"); }
}
static void InstallCameraTraceHooks() {
    InstallTraceHook(g_hookConsoleEval, 0x004A1AD0, static_cast<CameraConsoleHook>(&Hooked_ConsoleEval), "Console_EvalFunc");
    InstallTraceHook(g_hookAIFirstPerson, 0x004A40E0, static_cast<CameraVoidHook>(&Hooked_AIFirstPerson), "AI_FirstPerson");
    InstallTraceHook(g_hookAINormal, 0x004A4370, static_cast<CameraVoidHook>(&Hooked_AINormal), "AI_Normal");
    InstallTraceHook(g_hookCheckKeys, 0x004A45C0, static_cast<CameraVoidHook>(&Hooked_CheckKeys), "CheckKeys");
    InstallTraceHook(g_hookChangeCamBySituation, 0x0069CD60, static_cast<HumanVoidHook>(&Hooked_ChangeCamBySituation), "ChangeCamModeBySituation");
    InstallTraceHook(g_hookSetCamModeMob, 0x00695570, static_cast<HumanMobHook>(&Hooked_SetCamModeMob), "SetCamModeMob");
    InstallTraceHook(g_hookChangeCamMode, 0x00695780, static_cast<HumanChangeCamModeHook>(&Hooked_HumanChangeCamMode), "oCAIHuman::ChangeCamMode");
    InstallTraceHook(g_hookHumanSetCamMode, 0x00695A60, static_cast<HumanSetCamModeHook>(&Hooked_HumanSetCamMode), "oCAIHuman::SetCamMode");
}
static void RemoveCameraTraceHooks() {
    if (g_hookHumanSetCamMode) { g_hookHumanSetCamMode->Detach(); delete g_hookHumanSetCamMode; g_hookHumanSetCamMode = nullptr; }
    if (g_hookChangeCamMode) { g_hookChangeCamMode->Detach(); delete g_hookChangeCamMode; g_hookChangeCamMode = nullptr; }
    if (g_hookSetCamModeMob) { g_hookSetCamModeMob->Detach(); delete g_hookSetCamModeMob; g_hookSetCamModeMob = nullptr; }
    if (g_hookChangeCamBySituation) { g_hookChangeCamBySituation->Detach(); delete g_hookChangeCamBySituation; g_hookChangeCamBySituation = nullptr; }
    if (g_hookCheckKeys) { g_hookCheckKeys->Detach(); delete g_hookCheckKeys; g_hookCheckKeys = nullptr; }
    if (g_hookAINormal) { g_hookAINormal->Detach(); delete g_hookAINormal; g_hookAINormal = nullptr; }
    if (g_hookAIFirstPerson) { g_hookAIFirstPerson->Detach(); delete g_hookAIFirstPerson; g_hookAIFirstPerson = nullptr; }
    if (g_hookConsoleEval) { g_hookConsoleEval->Detach(); delete g_hookConsoleEval; g_hookConsoleEval = nullptr; }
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
    zoptions->InsertChangeHandler("zFirstPerson", "Enabled", Change_FirstPersonPluginEnabled);
    g_firstPersonPluginEnabled = zoptions->ReadInt("zFirstPerson", "Enabled", 1) != 0;
}

void Game_Exit() {
    RemoveCameraTraceHooks();
    if (g_cameraTraceEnabled) {
        LogCameraTraceCallSummary();
        CameraTraceLog("=== TRACE STOPPED: plugin exit ===");
        g_cameraTraceEnabled = false;
    }
}

void Game_PreLoop() {}

void Game_Loop() {
    if (!g_firstPersonPluginEnabled || !Gothic_II_Addon::zinput) return;

    // KEY_RBRACKET is the Gothic/DirectInput scan code for ']'.
    if (Gothic_II_Addon::zinput->KeyToggled(KEY_RBRACKET)) {
        g_cameraTraceEnabled = !g_cameraTraceEnabled;
        g_cameraTraceSnapshotValid = false;

        if (g_cameraTraceEnabled) {
            ResetCameraTraceCallCounters();
            CameraTraceLog("=== TRACE STARTED: ']' pressed ===");
            LogCameraTraceSnapshot("INITIAL STATE");
        } else {
            LogCameraTraceCallSummary();
            CameraTraceLog("=== TRACE STOPPED: ']' pressed ===");
        }
        return;
    }

    if (!g_cameraTraceEnabled) return;

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_F))
        CameraTraceLog("INPUT: F pressed");

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_LBRACKET))
        CameraTraceLog("INPUT: '[' pressed");

    LogCameraTraceSnapshot("CAMERA STATE CHANGED");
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
CApplication* lpApplication = !CHECK_THIS_ENGINE ? Null : CApplication::CreateRefApplication(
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
