// zFirstPerson — G2A camera-state diagnostic logger.
// Press ']' to start/stop logging. The log is written beside the plugin DLL.

#include <cstdio>
#include <cstring>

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

void Game_Entry() {}

int Change_FirstPersonPluginEnabled(zCOptionEntry& entry) {
    g_firstPersonPluginEnabled = entry.varValueTemp.ToInt32() != 0;
    return 0;
}

void Game_Init() {
    InitializeCameraTracePath();

    if (!zoptions) return;
    zoptions->InsertChangeHandler("zFirstPerson", "Enabled", Change_FirstPersonPluginEnabled);
    g_firstPersonPluginEnabled = zoptions->ReadInt("zFirstPerson", "Enabled", 1) != 0;
}

void Game_Exit() {
    if (g_cameraTraceEnabled) {
        CameraTraceLog("=== TRACE STOPPED: plugin exit ===");
        g_cameraTraceEnabled = false;
    }
}

void Game_PreLoop() {}

void Game_Loop() {
    if (!g_firstPersonPluginEnabled || !Gothic_II_Addon::zinput) return;

    // KEY_RBRACKET is the Gothic/DirectInput scan code for ']'.
    if (Gothic_II_Addon::zinput->KeyToggled(Gothic_II_Addon::KEY_RBRACKET)) {
        g_cameraTraceEnabled = !g_cameraTraceEnabled;
        g_cameraTraceSnapshotValid = false;

        if (g_cameraTraceEnabled) {
            CameraTraceLog("=== TRACE STARTED: ']' pressed ===");
            LogCameraTraceSnapshot("INITIAL STATE");
        } else {
            CameraTraceLog("=== TRACE STOPPED: ']' pressed ===");
        }
        return;
    }

    if (!g_cameraTraceEnabled) return;

    if (Gothic_II_Addon::zinput->KeyToggled(Gothic_II_Addon::KEY_F))
        CameraTraceLog("INPUT: F pressed");

    if (Gothic_II_Addon::zinput->KeyToggled(Gothic_II_Addon::KEY_LBRACKET))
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
