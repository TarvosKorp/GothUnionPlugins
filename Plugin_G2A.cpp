// zFirstPerson — G2A first-person mode experiments.
namespace GOTHIC_ENGINE {

static bool g_nativeFirstPersonActive = false;
static bool g_delayedCameraLock = false;
static ULONGLONG g_cameraLockDeadline = 0;

static void SetNativeFirstPerson(bool enabled, bool directMode) {
    Gothic_II_Addon::zCAICamera* camera =
        Gothic_II_Addon::zCAICamera::current;
    if (!camera) return;

    if (enabled) {
        Gothic_II_Addon::zCAICamera::bCamChanges = 1;

        if (directMode) {
            // Home: bypass AI_FirstPerson and request the camera preset directly.
            Gothic_II_Addon::zSTRING firstPersonMode("CAMMODFIRSTPERSON");
            camera->SetMode(firstPersonMode, camera->targetVobList);

            g_delayedCameraLock = false;
            g_cameraLockDeadline = 0;
            Gothic_II_Addon::zCAICamera::bCamChanges = 0;
        } else {
            // Backslash: preserve the native transition and let it run for 2 seconds.
            camera->AI_FirstPerson();

            g_delayedCameraLock = true;
            g_cameraLockDeadline = GetTickCount64() + 2000;
        }
    } else {
        g_delayedCameraLock = false;
        g_cameraLockDeadline = 0;

        camera->AI_Normal();
        Gothic_II_Addon::zCAICamera::bCamChanges = 1;
    }

    g_nativeFirstPersonActive = enabled;
}

void Game_Entry() {}
void Game_Init() {
    g_nativeFirstPersonActive = false;
    g_delayedCameraLock = false;
    g_cameraLockDeadline = 0;
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false, false);
}
void Game_PreLoop() {}
void Game_Loop() {
    if (g_delayedCameraLock &&
        GetTickCount64() >= g_cameraLockDeadline) {
        Gothic_II_Addon::zCAICamera::bCamChanges = 0;
        g_delayedCameraLock = false;
        g_cameraLockDeadline = 0;
    }

    if (!Gothic_II_Addon::zinput) return;

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_HOME)) {
        SetNativeFirstPerson(!g_nativeFirstPersonActive, true);
        return;
    }

    if (Gothic_II_Addon::zinput->KeyToggled(KEY_BACKSLASH)) {
        SetNativeFirstPerson(!g_nativeFirstPersonActive, false);
    }
}
void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}
void Game_LoadBegin_NewGame() {
    g_nativeFirstPersonActive = false;
    g_delayedCameraLock = false;
    g_cameraLockDeadline = 0;
}
void Game_LoadEnd_NewGame() {}
void Game_LoadBegin_SaveGame() {
    g_nativeFirstPersonActive = false;
    g_delayedCameraLock = false;
    g_cameraLockDeadline = 0;
}
void Game_LoadEnd_SaveGame() {}
void Game_LoadBegin_ChangeLevel() {
    g_nativeFirstPersonActive = false;
    g_delayedCameraLock = false;
    g_cameraLockDeadline = 0;
}
void Game_LoadEnd_ChangeLevel() {}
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
