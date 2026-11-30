// zFirstPerson — direct first-person mode toggle for Gothic I Classic.
//
// Camera: after the native zCAICamera::DoAI runs, the camera vob is placed at
// the BIP01 HEAD world position. Yaw follows BIP01 NECK (low-pass filtered);
// pitch is driven by the mouse and clamped. The player's body is kept opaque
// while the head camera is active.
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
// Pitch (mouse-driven, values as in Plugin_G1_other.cpp)
// ---------------------------------------------------------------------------
static const float kMouseDegreesPerUnit = 0.2f;
static const float kPitchMinDegrees = -85.0f;
static const float kPitchMaxDegrees = 85.0f;
static float g_pitchDegrees = 0.0f;

// Eye point relative to BIP01 HEAD (the neck pivot): up and forward, placed on
// the outer edge of the neck as in Plugin_G1_other.cpp (which uses 9 / 2).
static const float kEyeHeight = 12.0f;
static const float kEyeForward = 4.0f;

// Per-frame blend factor for the horizontal yaw direction.
static const float kYawSmoothing = 0.15f;

static void UpdatePitchInput() {
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseWheel = 0.0f;
    Gothic_I_Classic::zinput->GetMousePos(mouseX, mouseY, mouseWheel);

    float next = g_pitchDegrees + mouseY * kMouseDegreesPerUnit;
    if (next < kPitchMinDegrees) next = kPitchMinDegrees;
    if (next > kPitchMaxDegrees) next = kPitchMaxDegrees;
    g_pitchDegrees = next;
}

// ---------------------------------------------------------------------------
// Head visibility. The saved visual holds one extra reference owned by the
// plugin; SetNodeVisual takes its own reference for the restored visual.
// ---------------------------------------------------------------------------
struct HeadState {
    Gothic_I_Classic::zCModel* model = nullptr;
    Gothic_I_Classic::zCModelNodeInst* node = nullptr;
    Gothic_I_Classic::zCModelNodeInst* neckNode = nullptr;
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
    g_head.neckNode = nullptr;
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
            Gothic_I_Classic::zSTRING neckName("BIP01 NECK");
            g_head.neckNode = model->SearchNode(neckName);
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

// Body alpha: the engine fades the player's body when the camera is inside it.
// Forced opaque while the head camera is active; the original values are
// restored when it is released.
struct BodyAlphaState {
    Gothic_I_Classic::oCNpc* npc = nullptr;
    bool alphaEnabled = false;
    float alpha = 1.0f;
};
static BodyAlphaState g_bodyAlpha;

static void UpdateBodyAlpha(bool bind, Gothic_I_Classic::oCNpc* npc) {
    if (bind && npc) {
        if (g_bodyAlpha.npc != npc) {
            g_bodyAlpha.npc = npc;
            g_bodyAlpha.alphaEnabled = npc->visualAlphaEnabled != 0;
            g_bodyAlpha.alpha = npc->visualAlpha;
        }
        npc->visualAlphaEnabled = 0;
        npc->visualAlpha = 1.0f;
        return;
    }
    if (g_bodyAlpha.npc) {
        // Restore only if it is still the same controlled player object.
        if (g_bodyAlpha.npc == npc) {
            npc->visualAlphaEnabled = g_bodyAlpha.alphaEnabled ? 1 : 0;
            npc->visualAlpha = g_bodyAlpha.alpha;
        }
        g_bodyAlpha.npc = nullptr;
    }
}

// Low-pass state of the horizontal yaw direction.
static bool g_yawValid = false;
static float g_yawX = 0.0f;
static float g_yawZ = 0.0f;

static void ApplyHeadCamera(
    Gothic_I_Classic::zCAICamera* camera,
    Gothic_I_Classic::zCVob* hostVob)
{
    Gothic_I_Classic::oCNpc* npc = Gothic_I_Classic::player;
    const bool bind = CanBindHeadCamera(camera, hostVob);

    UpdateHeadVisibility(bind, npc);
    UpdateBodyAlpha(bind, npc);
    if (!bind || !g_head.node) {
        g_yawValid = false;
        return;
    }

    UpdatePitchInput();

    Gothic_I_Classic::zCVob* camVob = camera->camVob;
    // Copy: keeps every matrix element the engine set, only the basis and
    // position below are replaced.
    Gothic_I_Classic::zMAT4 cameraWorld = camVob->trafoObjToWorld;

    // Position: the head node world origin, unsmoothed.
    const Gothic_I_Classic::zMAT4 headWorld =
        npc->GetTrafoModelNodeToWorld(g_head.node);
    const Gothic_I_Classic::zVEC3 headPos = headWorld.GetTranslation();

    // Yaw: horizontal direction of BIP01 NECK. The vob's trafo does not follow
    // animated turns (mob use, beds); the neck is oriented forward relative to
    // the body and moves less than the head. Falls back to the head node when
    // the neck is missing.
    const Gothic_I_Classic::zMAT4 yawWorld = g_head.neckNode
        ? npc->GetTrafoModelNodeToWorld(g_head.neckNode)
        : headWorld;
    Gothic_I_Classic::zVEC3 forward = yawWorld.GetAtVector();
    forward[VY] = 0.0f;
    float forwardLen = std::sqrt(
        forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
    if (forwardLen < 0.2f) {
        // Head pointing straight up or down: fall back to the body facing.
        forward = npc->GetAtVectorWorld();
        forward[VY] = 0.0f;
        forwardLen = std::sqrt(
            forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
        if (forwardLen < 1e-6f)
            return;
    }
    forward[VX] /= forwardLen;
    forward[VZ] /= forwardLen;

    // Low-pass filter on the horizontal direction to damp animation jitter.
    if (!g_yawValid) {
        g_yawX = forward[VX];
        g_yawZ = forward[VZ];
        g_yawValid = true;
    } else {
        g_yawX += (forward[VX] - g_yawX) * kYawSmoothing;
        g_yawZ += (forward[VZ] - g_yawZ) * kYawSmoothing;
    }
    const float smoothedLen = std::sqrt(g_yawX * g_yawX + g_yawZ * g_yawZ);
    if (smoothedLen < 1e-6f) {
        g_yawValid = false;
        return;
    }
    forward = Gothic_I_Classic::zVEC3(
        g_yawX / smoothedLen, 0.0f, g_yawZ / smoothedLen);

    // Right: horizontal and perpendicular to forward. Pick the sign that
    // matches the engine's current right vector.
    Gothic_I_Classic::zVEC3 right(forward[VZ], 0.0f, -forward[VX]);
    const Gothic_I_Classic::zVEC3 engineRight = camVob->trafoObjToWorld.GetRightVector();
    if (right[VX] * engineRight[VX] + right[VZ] * engineRight[VZ] < 0.0f) {
        right[VX] = -right[VX];
        right[VZ] = -right[VZ];
    }

    // Pitch: rotate forward/up around the right axis. Positive pitch looks down.
    const float radians = g_pitchDegrees * 3.14159265358979f / 180.0f;
    const float cs = std::cos(radians);
    const float sn = std::sin(radians);
    Gothic_I_Classic::zVEC3 at(
        forward[VX] * cs,
        -sn,
        forward[VZ] * cs);
    Gothic_I_Classic::zVEC3 up(
        forward[VX] * sn,
        cs,
        forward[VZ] * sn);

    cameraWorld.SetRightVector(right);
    cameraWorld.SetUpVector(up);
    cameraWorld.SetAtVector(at);
    Gothic_I_Classic::zVEC3 eyePos = headPos;
    eyePos[VX] += forward[VX] * kEyeForward;
    eyePos[VY] += kEyeHeight;
    eyePos[VZ] += forward[VZ] * kEyeForward;
    cameraWorld.SetTranslation(eyePos);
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

    g_pitchDegrees = 0.0f;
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
