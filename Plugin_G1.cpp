// zFirstPerson — direct first-person mode toggle for Gothic I Classic.
namespace GOTHIC_ENGINE {

static bool g_nativeFirstPersonActive = false;

static void SetNativeFirstPerson(bool enabled) {
    Gothic_I_Classic::zCAICamera* camera =
        Gothic_I_Classic::zCAICamera::current;
    if (!camera) return;

    // SetMode selects the final preset directly; no AI_FirstPerson/AI_Normal
    // transition is involved.
    Gothic_I_Classic::zCAICamera::bCamChanges = 1;
    Gothic_I_Classic::zSTRING mode(
        enabled ? "CAMMODFIRSTPERSON" : "CAMMODNORMAL");
    camera->SetMode(mode, camera->targetVobList);
    Gothic_I_Classic::zCAICamera::bCamChanges = enabled ? 0 : 1;

    g_nativeFirstPersonActive = enabled;
}

void Game_Entry() {}
void Game_Init() {
    g_nativeFirstPersonActive = false;
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false);
}
void Game_PreLoop() {}
void Game_Loop() {
    if (!Gothic_I_Classic::zinput) return;
    if (!Gothic_I_Classic::zinput->KeyToggled(KEY_HOME)) return;

    SetNativeFirstPerson(!g_nativeFirstPersonActive);
}
void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}
void Game_LoadBegin_NewGame() { g_nativeFirstPersonActive = false; }
void Game_LoadEnd_NewGame() {}
void Game_LoadBegin_SaveGame() { g_nativeFirstPersonActive = false; }
void Game_LoadEnd_SaveGame() {}
void Game_LoadBegin_ChangeLevel() { g_nativeFirstPersonActive = false; }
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
