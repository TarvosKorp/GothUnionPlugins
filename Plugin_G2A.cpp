// zFirstPerson — native first-person toggle for Gothic II Addon.
namespace GOTHIC_ENGINE {

static bool g_nativeFirstPersonActive = false;
static int g_firstPersonLockDelay = 0;

static void SetNativeFirstPerson(bool enabled) {
    Gothic_II_Addon::zCAICamera* camera =
        Gothic_II_Addon::zCAICamera::current;
    if (!camera) return;

    if (enabled) {
        // Let the engine process the requested mode before locking camera changes.
        Gothic_II_Addon::zCAICamera::bCamChanges = 1;
        camera->AI_FirstPerson();

        // CAMMODFIRSTPERSON uses veloTrans=35 in the current G2A Caminst.
        // Override the runtime values so the camera reaches its target in one update.
        camera->veloTrans = 10000.0f;
        camera->veloRot = 10000.0f;

        g_firstPersonLockDelay = 1;
    } else {
        g_firstPersonLockDelay = 0;
        camera->AI_Normal();
        Gothic_II_Addon::zCAICamera::bCamChanges = 1;
    }

    g_nativeFirstPersonActive = enabled;
}

void Game_Entry() {}
void Game_Init() {
    g_nativeFirstPersonActive = false;
    g_firstPersonLockDelay = 0;
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false);
}
void Game_PreLoop() {}
void Game_Loop() {
    if (g_firstPersonLockDelay > 0) {
        --g_firstPersonLockDelay;
        if (g_firstPersonLockDelay == 0)
            Gothic_II_Addon::zCAICamera::bCamChanges = 0;
    }

    if (!Gothic_II_Addon::zinput) return;
    if (!Gothic_II_Addon::zinput->KeyToggled(KEY_HOME)) return;

    SetNativeFirstPerson(!g_nativeFirstPersonActive);
}
void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}
void Game_LoadBegin_NewGame() {
    g_nativeFirstPersonActive = false;
    g_firstPersonLockDelay = 0;
}
void Game_LoadEnd_NewGame() {}
void Game_LoadBegin_SaveGame() {
    g_nativeFirstPersonActive = false;
    g_firstPersonLockDelay = 0;
}
void Game_LoadEnd_SaveGame() {}
void Game_LoadBegin_ChangeLevel() {
    g_nativeFirstPersonActive = false;
    g_firstPersonLockDelay = 0;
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
