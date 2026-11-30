// zFirstPerson — direct first-person mode toggle for Gothic I Classic.
//
// Camera: after the native zCAICamera::DoAI runs, the camera vob is placed at
// the BIP01 HEAD world position. Its yaw is taken from the player's facing
// (no smoothing), its pitch is kept from the native camera.
// Head: hidden only while this binding is active, restored otherwise.
#include <cmath>
#include <cstring>

namespace GOTHIC_ENGINE {

static bool g_nativeFirstPersonActive = false;

// ---------------------------------------------------------------------------
// zCAICamera::DoAI hook
// ---------------------------------------------------------------------------
using DoAIHookFunction =
    void(__fastcall*)(Gothic_I_Classic::zCAICamera*, void*, Gothic_I_Classic::zCVob*, int&);

static const size_t kDoAIVtableSlot = 4;
static CInvoke<DoAIHookFunction>* g_doAIHook = nullptr;
static bool g_doAIHookTried = false;

// ---------------------------------------------------------------------------
// Head visibility. The saved visual holds one extra reference owned by the
// plugin; SetNodeVisual takes its own reference for the restored visual.
// ---------------------------------------------------------------------------
struct HeadState {
    Gothic_I_Classic::zCModel* model = nullptr;
    Gothic_I_Classic::zCModelNodeInst* node = nullptr;
    Gothic_I_Classic::zCVisual* savedVisual = nullptr;
};
static HeadState g_head;

static void ReleaseSavedHeadVisual() {
    if (g_head.savedVisual)
        g_head.savedVisual->Release();
    g_head.savedVisual = nullptr;
}

static void ResetHeadState() {
    ReleaseSavedHeadVisual();
    g_head.model = nullptr;
    g_head.node = nullptr;
}

// Hides or restores the BIP01 HEAD visual and refreshes g_head.node.
static void UpdateHeadVisibility(bool hide, Gothic_I_Classic::oCNpc* npc) {
    Gothic_I_Classic::zCModel* model = npc ? npc->GetModel() : nullptr;
    if (model != g_head.model) {
        // The model changed or disappeared: the saved visual belongs to the old
        // model, so only drop the plugin's reference.
        ResetHeadState();
        g_head.model = model;
        if (model) {
            Gothic_I_Classic::zSTRING headName("BIP01 HEAD");
            g_head.node = model->SearchNode(headName);
        }
    }
    if (!g_head.model || !g_head.node)
        return;

    if (hide) {
        if (!g_head.savedVisual && g_head.node->nodeVisual) {
            g_head.savedVisual = g_head.node->nodeVisual;
            g_head.savedVisual->AddRef();
            g_head.model->SetNodeVisual(g_head.node, nullptr, 0);
        }
    }
    else if (g_head.savedVisual) {
        if (g_head.node->nodeVisual == nullptr)
            g_head.model->SetNodeVisual(g_head.node, g_head.savedVisual, 0);
        ReleaseSavedHeadVisual();
    }
}

// ---------------------------------------------------------------------------
// Camera binding
// ---------------------------------------------------------------------------
static bool CanBindHeadCamera(
    Gothic_I_Classic::zCAICamera* camera,
    Gothic_I_Classic::zCVob* hostVob)
{
    if (!g_nativeFirstPersonActive || !camera || !Gothic_I_Classic::player)
        return false;
    if (camera != Gothic_I_Classic::zCAICamera::current)
        return false;
    if (camera->camVob != hostVob || !camera->camVob)
        return false;
    if (camera->target != Gothic_I_Classic::player)
        return false;
    if (camera->inCutsceneMode || camera->dialogCam != nullptr)
        return false;
    if (std::strcmp(camera->curcammode.ToChar(), "CAMMODFIRSTPERSON") != 0)
        return false;
    return true;
}

static void ApplyHeadCamera(
    Gothic_I_Classic::zCAICamera* camera,
    Gothic_I_Classic::zCVob* hostVob)
{
    Gothic_I_Classic::oCNpc* npc = Gothic_I_Classic::player;
    const bool bind = CanBindHeadCamera(camera, hostVob);

    UpdateHeadVisibility(bind, npc);
    if (!bind || !g_head.node)
        return;

    Gothic_I_Classic::zCVob* camVob = camera->camVob;

    // Position: the head node world origin, unsmoothed.
    const Gothic_I_Classic::zMAT4 headWorld =
        npc->GetTrafoModelNodeToWorld(g_head.node);
    const Gothic_I_Classic::zVEC3 headPos = headWorld.GetTranslation();

    // Yaw: rotate the native camera basis around world Y until its horizontal
    // facing matches the player's. Pitch and roll stay native.
    const Gothic_I_Classic::zVEC3 nativeAt = camVob->trafoObjToWorld.GetAtVector();
    const Gothic_I_Classic::zVEC3 playerAt = npc->GetAtVectorWorld();
    const float nativeYaw = std::atan2(nativeAt[VX], nativeAt[VZ]);
    const float playerYaw = std::atan2(playerAt[VX], playerAt[VZ]);
    const float delta = playerYaw - nativeYaw;
    const float c = std::cos(delta);
    const float s = std::sin(delta);

    auto rotateY = [c, s](const Gothic_I_Classic::zVEC3& v) {
        return Gothic_I_Classic::zVEC3(
            v[VX] * c + v[VZ] * s,
            v[VY],
            -v[VX] * s + v[VZ] * c);
    };

    const Gothic_I_Classic::zMAT4& native = camVob->trafoObjToWorld;
    Gothic_I_Classic::zMAT4 cameraWorld;
    cameraWorld.SetRightVector(rotateY(native.GetRightVector()));
    cameraWorld.SetUpVector(rotateY(native.GetUpVector()));
    cameraWorld.SetAtVector(rotateY(native.GetAtVector()));
    cameraWorld.SetTranslation(headPos);
    camVob->SetTrafoObjToWorld(cameraWorld);
}

static void __fastcall Hooked_zCAICamera_DoAI(
    Gothic_I_Classic::zCAICamera* camera,
    void* ignoredEdx,
    Gothic_I_Classic::zCVob* hostVob,
    int& state)
{
    static_cast<DoAIHookFunction>(*g_doAIHook)(camera, ignoredEdx, hostVob, state);
    ApplyHeadCamera(camera, hostVob);
}

static void InstallDoAIHook() {
    if (g_doAIHook || g_doAIHookTried)
        return;
    Gothic_I_Classic::zCAICamera* camera = Gothic_I_Classic::zCAICamera::GetCurrent();
    if (!camera)
        return;
    g_doAIHookTried = true;

    void** vtable = *reinterpret_cast<void***>(camera);
    void* entry = vtable[kDoAIVtableSlot];
    g_doAIHook = new CInvoke<DoAIHookFunction>(
        entry,
        static_cast<DoAIHookFunction>(&Hooked_zCAICamera_DoAI),
        IVK_NORMAL);
    if (!CCallBack::IsHooked(const_cast<THookInfo&>(g_doAIHook->GetHookInfo()))) {
        delete g_doAIHook;
        g_doAIHook = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Mode switch
// ---------------------------------------------------------------------------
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
    ResetHeadState();
}
void Game_PreLoop() {}
void Game_Loop() {
    InstallDoAIHook();

    if (!Gothic_I_Classic::zinput) return;
    if (!Gothic_I_Classic::zinput->KeyToggled(KEY_HOME)) return;

    SetNativeFirstPerson(!g_nativeFirstPersonActive);
}
void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}
void Game_LoadBegin_NewGame() { g_nativeFirstPersonActive = false; ResetHeadState(); }
void Game_LoadEnd_NewGame() {}
void Game_LoadBegin_SaveGame() { g_nativeFirstPersonActive = false; ResetHeadState(); }
void Game_LoadEnd_SaveGame() {}
void Game_LoadBegin_ChangeLevel() { g_nativeFirstPersonActive = false; ResetHeadState(); }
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
