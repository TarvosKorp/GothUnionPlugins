// zFirstPerson — direct first-person mode toggle for Gothic II Addon.
//
// Camera: after the native zCAICamera::DoAI runs, the camera vob is placed at
// the BIP01 HEAD, lifted and pushed forward (plus a neck-compensation term
// while looking down). Yaw follows a model bone (low-pass filtered): the root
// while moving, a configurable one in mobsi poses; pitch is driven by the
// mouse and clamped. The player's body is kept opaque while the head camera is
// active.
// Head: hidden only while this binding is active, re-hidden every frame (the
// engine re-attaches the head visual on armor changes), restored otherwise.
// Head attachments (anything at or below BIP01 HEAD) are hidden the same way,
// and in the native G2A soft-skin pass triangles rigidly bound to BIP01 HEAD
// and its child bones are degenerated in a temporary index buffer.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace GOTHIC_ENGINE {

static bool g_nativeFirstPersonActive = false;

// ---------------------------------------------------------------------------
// zCAICamera::DoAI hook
// ---------------------------------------------------------------------------
using DoAIHookFunction =
    void(__fastcall*)(Gothic_II_Addon::zCAICamera*, void*, Gothic_II_Addon::zCVob*, int&);

static const size_t kDoAIVtableSlot = 4;
static CInvoke<DoAIHookFunction>* g_doAIHook = nullptr;
static bool g_doAIHookTried = false;

// ---------------------------------------------------------------------------
// Input hooks: the engine's GAME_LOOK and body turning
// ---------------------------------------------------------------------------
using GetStateHookFunction =
    float(__fastcall*)(Gothic_II_Addon::zCInput*, void*, unsigned short);
static CInvoke<GetStateHookFunction>* g_getStateHook = nullptr;
static bool g_getStateHookTried = false;

using PCTurningsHookFunction =
    void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*, int);
static CInvoke<PCTurningsHookFunction>* g_pcTurningsHook = nullptr;
static bool g_pcTurningsHookTried = false;

static const uintptr_t kGetStateAddress = 0x4D4D30;
static const uintptr_t kPCTurningsAddress = 0x69A940;

static float g_lookKeyState = 0.0f;

// ---------------------------------------------------------------------------
// Mouse look: pitch, free look and lookback
// ---------------------------------------------------------------------------
static const float kMouseDegreesPerUnit = 0.6f;
// Normal (body-coupled) pitch: reduced by 20% (0.80x).
static const float kNormalPitchScale = 0.80f;
// Normal (body-coupled) idle horizontal turn boost: +30% (extra +0.30x on top of 1.0x).
static const float kNormalIdleTurnBoost = 0.30f;
// Free-look (overview / non-blacklisted states) yaw & pitch: reduced by 30% (0.70x).
static const float kFreeLookScale = 0.70f;

static const float kPitchMinDegrees = -85.0f;
static const float kPitchMaxDegrees = 85.0f;
static float g_pitchDegrees = 0.0f;

static const float kFreeYawMaxDegrees = 85.0f;
static const float kFreeYawReturnSpeed = 240.0f; // degrees per second
static const float kFreeYawSmoothTime = 0.05f;   // like the body yaw filter
static float g_freeYawDegrees = 0.0f;            // input target
static float g_freeYawSmoothed = 0.0f;           // applied to the camera

static const float kLookBackYawDegrees = 180.0f;
static const float kLookBackBackwardOffset = 25.0f;
static const float kLookStateTime = 0.25f; // blend in/out, seconds
static float g_lookWeight = 0.0f;

static const float kIdleSpeed = 4.0f;  // cm/s
static const float kMoveHoldSeconds = 0.06f;
static bool g_lastPlayerPositionValid = false;
static Gothic_II_Addon::zVEC3 g_lastPlayerPosition;
static float g_speedReleaseSeconds = 0.0f; // time since the last fast frame
static float g_playerSpeed = 0.0f;

// Combat sticky lock: prevents brief frame drops of weaponMode/bodyState on
// melee hit impact from unlocking free-look mid-fight.
static const float kCombatLockHoldSeconds = 0.45f;
static float g_combatLockHoldTimer = 0.0f;

// Document screen detector (tracks when a document/book/map view opens via
// oCItem::UseItem / zCView::Open or zinput mouse/pause state).
static bool g_documentScreenActive = false;

// Menu options (section zFirtsPerson of Gothic.ini), see Plugin.d.
static bool g_pluginEnabled = true;

// Camera offsets.
static float g_cameraHeightOffset = 11.0f;
static float g_cameraForwardOffset = 3.0f;
static float g_horizontalFovDegrees = 120.0f;

// Near clip plane. Applied only after the option is stored in Gothic.ini;
// until then the engine value is kept.
static float g_nearClipZ = 5.0f;
static bool g_nearClipEnabled = false;

// Neck compensation while looking down.
static const float kNeckForwardStartPitch = 15.0f;
static const float kNeckForwardFullPitch = 75.0f;
static float g_neckForwardMaximum = 15.0f;

static const float kMillisecondsToSeconds = 0.001f;
static const float kMaximumFrameTime = 0.25f; // seconds
static const float kYawTime = 0.045f;

static const float kYawInfluenceMobsi = 1.0f;
static const float kYawInfluenceCombat = 0.0f;
static const float kYawInfluenceTime = 0.2f;
static const float kYawInfluenceMovementTime = 0.5f;

static float g_yawInfluenceMovement = 0.1f;
static const int kYawInfluenceMovementSteps = 9; // 0..80%, step 10%

static const char* const kMobsiParentNames[] = {
    "BIP01", "BIP01 PELVIS", "BIP01 SPINE", "BIP01 NECK", "BIP01 HEAD"
};
static const int kMobsiParentCount =
    sizeof(kMobsiParentNames) / sizeof(kMobsiParentNames[0]);
static int g_mobsiParent = 0;

static const float kYawBoneSignMinimum = 0.3f;

static const float kFovToleranceDegrees = 0.01f;
static const float kPiValue = 3.14159265358979f;

static bool MenuOwnsMouse() {
    return Gothic_II_Addon::zCMenu::GetActive() != nullptr;
}

static bool LookKeyDown() {
    return g_lookKeyState > 0.5f;
}

static bool FullDialogIsActive(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return false;
    if (Gothic_II_Addon::oCInformationManager::GetInformationManager().HasFinished() == 0)
        return true;
    if (Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->array_view_visible[
            Gothic_II_Addon::oCGame::GAME_VIEW_CONVERSATION] != 0)
        return true;
    return false;
}

static bool DialogIsActive(Gothic_II_Addon::oCNpc* npc) {
    return FullDialogIsActive(npc);
}

static void SyncDialogFreeYaw(bool dialogActive, float deltaTime) {
    static bool wasDialogActive = false;
    if (dialogActive || wasDialogActive) {
        g_freeYawDegrees = 0.0f;
        if (!dialogActive && wasDialogActive) {
            g_freeYawSmoothed = 0.0f;
        } else if (deltaTime > 0.0f) {
            const float freeAlpha =
                1.0f - std::exp(-deltaTime / kFreeYawSmoothTime);
            g_freeYawSmoothed += (0.0f - g_freeYawSmoothed) * freeAlpha;
            if (std::fabs(g_freeYawSmoothed) < 0.01f)
                g_freeYawSmoothed = 0.0f;
        } else {
            g_freeYawSmoothed = 0.0f;
        }
    }
    wasDialogActive = dialogActive;
}


// Low-pass state of the horizontal yaw direction.
static bool g_yawValid = false;
static float g_yawX = 0.0f;
static float g_yawZ = 0.0f;
static float g_yawInfluence = g_yawInfluenceMovement;

// ---------------------------------------------------------------------------
// Dedicated Dialog Camera & Rotation State (isolated from normal FP & free-look)
// ---------------------------------------------------------------------------
static const float kDialogSensitivityScale = 0.5f;
static const float kDialogMaxAngleDegrees = 5.0f;
static const float kDialogPitchDownOffsetDegrees = 6.0f;
static const float kDialogSmoothTime = 0.14f;
static const float kDialogBlendTime = 0.45f;
static const float kDialogZoomFactor = 2.0f;

static float g_dialogYawTarget = 0.0f;
static float g_dialogYawSmoothed = 0.0f;
static float g_dialogPitchTarget = 0.0f;
static float g_dialogPitchSmoothed = 0.0f;
static float g_dialogBlend = 0.0f;
static Gothic_II_Addon::oCNpc* g_dialogPartner = nullptr;
static bool g_wasInDialog = false;

static Gothic_II_Addon::oCNpc* GetDialogPartner(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return nullptr;

    Gothic_II_Addon::oCNpc* partner = npc->GetTalkingWith();
    if (partner && partner != npc)
        return partner;

    Gothic_II_Addon::oCNpc* focusNpc = npc->GetFocusNpc();
    if (focusNpc && focusNpc != npc)
        return focusNpc;

    Gothic_II_Addon::zCAICamera* cam = Gothic_II_Addon::zCAICamera::current;
    if (cam) {
        if (cam->target && cam->target != npc) {
            Gothic_II_Addon::oCNpc* targetNpc =
                Gothic_II_Addon::zDYNAMIC_CAST<Gothic_II_Addon::oCNpc>(cam->target);
            if (targetNpc && targetNpc != npc)
                return targetNpc;
        }
        const int count = cam->targetVobList.GetNum();
        for (int i = 0; i < count; ++i) {
            Gothic_II_Addon::zCVob* vob = cam->targetVobList[i];
            if (!vob || vob == npc)
                continue;
            Gothic_II_Addon::oCNpc* listNpc =
                Gothic_II_Addon::zDYNAMIC_CAST<Gothic_II_Addon::oCNpc>(vob);
            if (listNpc && listNpc != npc)
                return listNpc;
        }
    }

    return nullptr;
}

static bool GetNpcHeadWorldPosition(
    Gothic_II_Addon::oCNpc* targetNpc,
    Gothic_II_Addon::zVEC3& outHeadPos)
{
    if (!targetNpc)
        return false;
    Gothic_II_Addon::zCModel* model = targetNpc->GetModel();
    if (model) {
        Gothic_II_Addon::zSTRING headName("BIP01 HEAD");
        Gothic_II_Addon::zCModelNodeInst* headNode = model->SearchNode(headName);
        if (!headNode) {
            Gothic_II_Addon::zSTRING altName("HEAD");
            headNode = model->SearchNode(altName);
        }
        if (headNode) {
            outHeadPos = targetNpc->GetTrafoModelNodeToWorld(headNode).GetTranslation();
            return true;
        }
    }
    const Gothic_II_Addon::zVEC3 pos = targetNpc->GetPositionWorld();
    outHeadPos = pos + Gothic_II_Addon::zVEC3(0.0f, 165.0f, 0.0f);
    return true;
}

static float SmoothStep01(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static void ResetDialogCameraImmediate() {
    g_dialogYawTarget = 0.0f;
    g_dialogYawSmoothed = 0.0f;
    g_dialogPitchTarget = 0.0f;
    g_dialogPitchSmoothed = 0.0f;
    g_dialogBlend = 0.0f;
    g_dialogPartner = nullptr;
    g_wasInDialog = false;
}

static void UpdateDialogCameraState(
    Gothic_II_Addon::oCNpc* npc,
    bool inDialog,
    float deltaTime)
{
    if (inDialog) {
        Gothic_II_Addon::oCNpc* currentPartner = GetDialogPartner(npc);
        if (!g_wasInDialog) {
            g_dialogYawTarget = 0.0f;
            g_dialogYawSmoothed = 0.0f;
            g_dialogPitchTarget = 0.0f;
            g_dialogPitchSmoothed = 0.0f;
            g_dialogBlend = 0.0f;
            g_dialogPartner = currentPartner;
            g_freeYawDegrees = 0.0f;
            g_freeYawSmoothed = 0.0f;
            g_lookWeight = 0.0f;
        } else if (currentPartner) {
            g_dialogPartner = currentPartner;
        }

        if (Gothic_II_Addon::zinput && !MenuOwnsMouse()) {
            float mx = 0.0f, my = 0.0f, mw = 0.0f;
            Gothic_II_Addon::zinput->GetMousePos(mx, my, mw);
            const float stepScale = kMouseDegreesPerUnit * kDialogSensitivityScale;

            float nextYaw = g_dialogYawTarget - mx * stepScale;
            if (nextYaw < -kDialogMaxAngleDegrees) nextYaw = -kDialogMaxAngleDegrees;
            if (nextYaw > kDialogMaxAngleDegrees) nextYaw = kDialogMaxAngleDegrees;
            g_dialogYawTarget = nextYaw;

            float nextPitch = g_dialogPitchTarget + my * stepScale;
            if (nextPitch < -kDialogMaxAngleDegrees) nextPitch = -kDialogMaxAngleDegrees;
            if (nextPitch > kDialogMaxAngleDegrees) nextPitch = kDialogMaxAngleDegrees;
            g_dialogPitchTarget = nextPitch;
        }

        if (deltaTime <= 0.0f) {
            g_dialogYawSmoothed = g_dialogYawTarget;
            g_dialogPitchSmoothed = g_dialogPitchTarget;
            g_dialogBlend = 1.0f;
        } else {
            const float lookAlpha = 1.0f - std::exp(-deltaTime / kDialogSmoothTime);
            g_dialogYawSmoothed += (g_dialogYawTarget - g_dialogYawSmoothed) * lookAlpha;
            g_dialogPitchSmoothed += (g_dialogPitchTarget - g_dialogPitchSmoothed) * lookAlpha;

            const float blendAlpha = 1.0f - std::exp(-deltaTime / (kDialogBlendTime * 0.45f));
            g_dialogBlend += (1.0f - g_dialogBlend) * blendAlpha;
            if (g_dialogBlend > 0.999f) g_dialogBlend = 1.0f;
        }
        g_wasInDialog = true;
    } else {
        g_dialogPartner = nullptr;
        g_dialogYawTarget = 0.0f;
        if (g_wasInDialog || g_dialogBlend > 0.0f) {
            g_freeYawDegrees = 0.0f;
            g_freeYawSmoothed = 0.0f;
            g_lookWeight = 0.0f;
            if (deltaTime <= 0.0f) {
                ResetDialogCameraImmediate();
                g_yawValid = false;
            } else {
                const float lookAlpha = 1.0f - std::exp(-deltaTime / kDialogSmoothTime);
                g_dialogYawSmoothed += (0.0f - g_dialogYawSmoothed) * lookAlpha;
                g_dialogPitchSmoothed += (0.0f - g_dialogPitchSmoothed) * lookAlpha;

                const float exitAlpha = 1.0f - std::exp(-deltaTime / (kDialogBlendTime * 0.3f));
                g_dialogBlend += (0.0f - g_dialogBlend) * exitAlpha;
                if (g_dialogBlend < 0.005f) {
                    ResetDialogCameraImmediate();
                    g_yawValid = false;
                }
            }
        }
    }
}

static bool InventoryIsOpen(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return false;
    if (npc->inventory2.IsOpen() != 0)
        return true;
    if (npc->openinventory != 0)
        return true;
    return npc->GetBodyState() == Gothic_II_Addon::BS_INVENTORY;
}

// Detects reading a document / book / letter / map on screen.
// In Gothic II, when a document view (oCDocumentManager / zCView) opens,
// the hero returns to BS_STAND while the game is NOT paused, MenuOwnsMouse()
// is false, and either:
// 1. npc->interactItem is still set with ITM_CAT_DOCS, OR
// 2. The mouse cursor / zCView modal is active (zinput->GetMouseIdle() == 0 or
//    oCDocumentManager::GetDocumentManager() has an active document, or the
//    player's AI/turning is blocked by the document screen).
static bool MapDocumentIsOpen() {
    Gothic_II_Addon::oCDocumentManager& manager =
        Gothic_II_Addon::oCDocumentManager::GetDocumentManager();
    Gothic_II_Addon::zCListSort<Gothic_II_Addon::oCViewDocument>* node =
        manager.ListDocuments;
    for (int guard = 0; node && guard < 32; node = node->next, ++guard) {
        Gothic_II_Addon::oCViewDocument* view = node->data;
        if (!view)
            continue;
        const unsigned int vptr = *reinterpret_cast<const unsigned int*>(view);
        if (vptr == 0x83BACC || vptr == 0x83BA9C || vptr == 0x83BAA4)
            return true;
    }
    return false;
}

static bool DocumentIsOpen(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return false;
    if (MapDocumentIsOpen())
        return true;
    if (npc->interactItem != nullptr &&
        npc->interactItem->mainflag == Gothic_II_Addon::ITM_CAT_DOCS)
        return true;
    return g_documentScreenActive;
}

static bool ViewIsPaused(Gothic_II_Addon::oCNpc* npc) {
    return MenuOwnsMouse() && !DialogIsActive(npc) && !DocumentIsOpen(npc);
}

static void UpdateMovementState(
    Gothic_II_Addon::oCNpc* npc,
    float deltaTime)
{
    if (!npc || deltaTime <= 0.0f) {
        g_lastPlayerPositionValid = false;
        g_speedReleaseSeconds = kMoveHoldSeconds;
        g_playerSpeed = 0.0f;
        return;
    }
    const Gothic_II_Addon::zVEC3 position = npc->GetPositionWorld();
    if (!g_lastPlayerPositionValid) {
        g_lastPlayerPosition = position;
        g_lastPlayerPositionValid = true;
        g_speedReleaseSeconds = kMoveHoldSeconds;
        g_playerSpeed = 0.0f;
        return;
    }
    const float dx = position[VX] - g_lastPlayerPosition[VX];
    const float dy = position[VY] - g_lastPlayerPosition[VY];
    const float dz = position[VZ] - g_lastPlayerPosition[VZ];
    g_lastPlayerPosition = position;
    g_playerSpeed = std::sqrt(dx * dx + dy * dy + dz * dz) / deltaTime;
    if (g_playerSpeed > kIdleSpeed)
        g_speedReleaseSeconds = 0.0f;
    else
        g_speedReleaseSeconds += deltaTime;
}

static bool PlayerIsMoving() {
    return g_playerSpeed > kIdleSpeed ||
        g_speedReleaseSeconds < kMoveHoldSeconds;
}

static bool PlayerIsRunning(Gothic_II_Addon::oCNpc* npc) {
    if (g_playerSpeed <= kIdleSpeed)
        return false;
    Gothic_II_Addon::oCAniCtrl_Human* anictrl = npc->GetAnictrl();
    return anictrl != nullptr &&
        anictrl->walkmode == Gothic_II_Addon::ANI_WALKMODE_RUN;
}

static bool BodyStateIsCombat(int state) {
    switch (state) {
    case Gothic_II_Addon::BS_AIMNEAR:
    case Gothic_II_Addon::BS_AIMFAR:
    case Gothic_II_Addon::BS_HIT:
    case Gothic_II_Addon::BS_PARADE:
    case Gothic_II_Addon::BS_CASTING:
        return true;
    default:
        return false;
    }
}

static bool BodyStateIsLocomotion(int state) {
    switch (state) {
    case Gothic_II_Addon::BS_STAND:
    case Gothic_II_Addon::BS_WALK:
    case Gothic_II_Addon::BS_SNEAK:
    case Gothic_II_Addon::BS_RUN:
    case Gothic_II_Addon::BS_SPRINT:
    case Gothic_II_Addon::BS_SWIM:
    case Gothic_II_Addon::BS_CRAWL:
    case Gothic_II_Addon::BS_DIVE:
    case Gothic_II_Addon::BS_JUMP:
    case Gothic_II_Addon::BS_CLIMB:
    case Gothic_II_Addon::BS_FALL:
        return true;
    default:
        return false;
    }
}

// Reliable combat check: checks weaponMode, fullBodyState flags, bodyState,
// anictrl->weaponMode, and a sticky timer so a melee impact frame never
// momentarily drops out of combat mode.
static bool PlayerIsInCombat(Gothic_II_Addon::oCNpc* npc, float deltaTime) {
    if (!npc)
        return false;

    const int weaponMode = npc->GetWeaponMode();
    const int bodyState = npc->GetBodyState();
    const int fullBodyState = npc->GetFullBodyState();

    // Check NPC weapon mode, combat body states, and weapon/combat bits in fullBodyState.
    const bool activeCombat =
        weaponMode != Gothic_II_Addon::NPC_WEAPON_NONE ||
        BodyStateIsCombat(bodyState) ||
        BodyStateIsCombat(fullBodyState & 0x7F);

    if (activeCombat) {
        g_combatLockHoldTimer = kCombatLockHoldSeconds;
        return true;
    }

    if (g_combatLockHoldTimer > 0.0f) {
        if (deltaTime > 0.0f)
            g_combatLockHoldTimer -= deltaTime;
        if (g_combatLockHoldTimer > 0.0f)
            return true;
        g_combatLockHoldTimer = 0.0f;
    }

    return false;
}

// ---------------------------------------------------------------------------
// Input hooks
// ---------------------------------------------------------------------------
static float __fastcall Hooked_zCInput_GetState(
    Gothic_II_Addon::zCInput* input,
    void* ignoredEdx,
    unsigned short key)
{
    const float value = static_cast<GetStateHookFunction>(*g_getStateHook)(
        input, ignoredEdx, key);

    if (key == (unsigned short)GAME_LOOK) {
        g_lookKeyState = value;
        if (g_nativeFirstPersonActive &&
            !ViewIsPaused(Gothic_II_Addon::player))
            return 0.0f;
    }
    else if (key == (unsigned short)GAME_LOOK_FP) {
        if (g_nativeFirstPersonActive &&
            !ViewIsPaused(Gothic_II_Addon::player))
            return 0.0f;
    }
    return value;
}

// Tracks how many frames PC_Turnings has NOT been called while the game is
// unpaused, not in menu, not in inventory, not in dialogue, and player is in
// BS_STAND. When a document/book/map view is open on screen, Gothic's modal
// document handler intercepts input BEFORE oCAIHuman::PC_Turnings runs!
static int g_framesWithoutTurnings = 0;

static void __fastcall Hooked_oCAIHuman_PC_Turnings(
    Gothic_II_Addon::oCAIHuman* self,
    void* ignoredEdx,
    int mode)
{
    if (self && self->npc && self->npc == Gothic_II_Addon::player) {
        g_framesWithoutTurnings = 0;
        g_documentScreenActive = false;

        if (g_nativeFirstPersonActive) {
            Gothic_II_Addon::oCNpc* npc = self->npc;
            const bool inCombat = PlayerIsInCombat(npc, 0.0f);
            if (!ViewIsPaused(npc) && LookKeyDown() &&
                g_playerSpeed <= kIdleSpeed &&
                !inCombat &&
                !DialogIsActive(npc) && !npc->IsDead())
            {
                return;
            }

            // Apply +30% horizontal turn sensitivity when standing still in
            // normal body-coupled mode (not moving, not free-looking, and not
            // viewing a map document where an external map plugin handles turning).
            if (!ViewIsPaused(npc) && !LookKeyDown() &&
                g_playerSpeed <= kIdleSpeed &&
                !DialogIsActive(npc) && !InventoryIsOpen(npc) &&
                !MapDocumentIsOpen() &&
                Gothic_II_Addon::zinput)
            {
                float mx = 0.0f, my = 0.0f, mw = 0.0f;
                Gothic_II_Addon::zinput->GetMousePos(mx, my, mw);
                if (mx != 0.0f) {
                    const float extraYaw =
                        mx * kMouseDegreesPerUnit * kNormalIdleTurnBoost;
                    npc->RotateWorldY(extraYaw);
                }
            }
        }
    }

    static_cast<PCTurningsHookFunction>(*g_pcTurningsHook)(
        self, ignoredEdx, mode);
}

static void InstallInputHooks() {
    if (!g_getStateHook && !g_getStateHookTried) {
        g_getStateHookTried = true;
        g_getStateHook = new CInvoke<GetStateHookFunction>(
            reinterpret_cast<void*>(
                static_cast<uintptr_t>(kGetStateAddress)),
            reinterpret_cast<void*>(&Hooked_zCInput_GetState),
            IVK_NORMAL);
        if (!CCallBack::IsHooked(
                const_cast<THookInfo&>(g_getStateHook->GetHookInfo()))) {
            delete g_getStateHook;
            g_getStateHook = nullptr;
        }
    }

    if (!g_pcTurningsHook && !g_pcTurningsHookTried) {
        g_pcTurningsHookTried = true;
        g_pcTurningsHook = new CInvoke<PCTurningsHookFunction>(
            reinterpret_cast<void*>(
                static_cast<uintptr_t>(kPCTurningsAddress)),
            reinterpret_cast<void*>(&Hooked_oCAIHuman_PC_Turnings),
            IVK_NORMAL);
        if (!CCallBack::IsHooked(
                const_cast<THookInfo&>(g_pcTurningsHook->GetHookInfo()))) {
            delete g_pcTurningsHook;
            g_pcTurningsHook = nullptr;
        }
    }
}

static void ResetViewState() {
    g_freeYawDegrees = 0.0f;
    g_freeYawSmoothed = 0.0f;
    ResetDialogCameraImmediate();
    g_lookWeight = 0.0f;
    g_lastPlayerPositionValid = false;
    g_speedReleaseSeconds = kMoveHoldSeconds;
    g_playerSpeed = 0.0f;
    g_combatLockHoldTimer = 0.0f;
    g_framesWithoutTurnings = 0;
    g_documentScreenActive = false;
}

// ---------------------------------------------------------------------------
// Runtime state monitor (Home key)
// ---------------------------------------------------------------------------
static bool g_monitorEnabled = false;
static bool g_homeKeyWasDown = false;
static FILE* g_monitorFile = nullptr;
static std::string g_lastMonitorSignature;
static float g_monitorElapsedSeconds = 0.0f;

static bool BuildMonitorLogPath(char* out, size_t size) {
    if (!out || size == 0)
        return false;
    out[0] = '\0';

    char modulePath[MAX_PATH] = {};
    HMODULE module = nullptr;
    if (::GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&g_monitorFile), &module) &&
        module && ::GetModuleFileNameA(module, modulePath, MAX_PATH) > 0) {
        char* lastSlash = std::strrchr(modulePath, '\\');
        if (lastSlash)
            *(lastSlash + 1) = '\0';
        else
            modulePath[0] = '\0';
        std::snprintf(out, size, "%szFirstPerson.log", modulePath);
        return true;
    }

    std::snprintf(out, size, "Autorun\\zFirstPerson.log");
    return true;
}

static void OpenMonitorLog() {
    if (g_monitorFile)
        return;
    char path[MAX_PATH] = {};
    BuildMonitorLogPath(path, sizeof(path));
    g_monitorFile = std::fopen(path, "w");
    if (g_monitorFile) {
        std::fprintf(g_monitorFile,
            "zFirstPerson state monitor\n"
            "path: %s\n"
            "Home toggles the monitor. State changes and 0.5 s FP windows.\n",
            path);
        std::fflush(g_monitorFile);
    }
}

static void CloseMonitorLog() {
    if (g_monitorFile) {
        std::fclose(g_monitorFile);
        g_monitorFile = nullptr;
    }
}

static void WriteMonitorLine(const char* text) {
    if (!g_monitorFile || !text)
        return;
    std::fputs(text, g_monitorFile);
    std::fflush(g_monitorFile);
}

static void UpdateMonitorToggle() {
    const bool homeDown = (::GetAsyncKeyState(VK_HOME) & 0x8000) != 0;
    if (homeDown && !g_homeKeyWasDown) {
        g_monitorEnabled = !g_monitorEnabled;
        g_lastMonitorSignature.clear();
        WriteMonitorLine(g_monitorEnabled
            ? "==== monitor ON ====\n"
            : "==== monitor OFF ====\n");
    }
    g_homeKeyWasDown = homeDown;
}

static void MonitorLogFrame(Gothic_II_Addon::oCNpc* npc) {
    if (!g_monitorEnabled || !g_monitorFile || !npc)
        return;

    const int bodyState = npc->GetBodyState();
    const int fullBodyState = npc->GetFullBodyState();
    const int weaponMode = npc->GetWeaponMode();
    const bool mobInteract = npc->interactMob != nullptr;
    const bool inventory = npc->openinventory != 0;
    const bool inventoryOpen = npc->inventory2.IsOpen() != 0;
    const bool dialog = npc->GetTalkingWith() != nullptr;
    const bool conversationView = Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->array_view_visible[
            Gothic_II_Addon::oCGame::GAME_VIEW_CONVERSATION] != 0;
    const bool menu = MenuOwnsMouse();
    const bool paused = Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->IsOnPause();
    const bool dead = npc->IsDead() != 0;
    const Gothic_II_Addon::zCAICamera* camera =
        Gothic_II_Addon::zCAICamera::current;
    const bool dialogCam = camera && camera->dialogCam != nullptr;
    const bool cutscene = camera && camera->inCutsceneMode != 0;
    const char* rawCameraMode = camera ? camera->curcammode.ToChar() : nullptr;
    const char* cameraMode = rawCameraMode ? rawCameraMode : "-";

    char signature[256];
    std::snprintf(signature, sizeof(signature),
        "b=%d f=%d w=%d mob=%d inv=%d invopen=%d dlg=%d conv=%d "
        "menu=%d pause=%d dead=%d cam=%s dcam=%d cut=%d doc=%d",
        bodyState, fullBodyState, weaponMode, mobInteract ? 1 : 0,
        inventory ? 1 : 0, inventoryOpen ? 1 : 0, dialog ? 1 : 0,
        conversationView ? 1 : 0, menu ? 1 : 0, paused ? 1 : 0,
        dead ? 1 : 0, cameraMode, dialogCam ? 1 : 0, cutscene ? 1 : 0,
        g_documentScreenActive ? 1 : 0);
    if (g_lastMonitorSignature == signature)
        return;
    g_lastMonitorSignature = signature;

    const Gothic_II_Addon::zSTRING stateName = npc->GetBodyStateName();
    const Gothic_II_Addon::zSTRING modifierNames =
        npc->GetBodyStateModifierNames();
    char line[512];
    std::snprintf(line, sizeof(line),
        "[%8.2fs] body=%s(%d) full=0x%X mods=%s | weapon=%d mob=%d "
        "inv=%d invopen=%d talk=%d conv=%d menu=%d pause=%d dead=%d doc=%d | "
        "cam=%s dcam=%d cut=%d\n",
        (double)g_monitorElapsedSeconds, stateName.ToChar(), bodyState,
        (unsigned int)fullBodyState, modifierNames.ToChar(),
        weaponMode, mobInteract ? 1 : 0, inventory ? 1 : 0,
        inventoryOpen ? 1 : 0, dialog ? 1 : 0, conversationView ? 1 : 0,
        menu ? 1 : 0, paused ? 1 : 0, dead ? 1 : 0,
        g_documentScreenActive ? 1 : 0, cameraMode,
        dialogCam ? 1 : 0, cutscene ? 1 : 0);
    WriteMonitorLine(line);
}

// ---------------------------------------------------------------------------
// Mouse & View Input
// ---------------------------------------------------------------------------
static void UpdateViewInput(
    Gothic_II_Addon::oCNpc* npc,
    float deltaTime)
{
    if (!npc)
        return;
    UpdateMovementState(npc, deltaTime);

    const bool inDialog = DialogIsActive(npc);
    const bool inInventory = InventoryIsOpen(npc);
    SyncDialogFreeYaw(inDialog, deltaTime);
    UpdateDialogCameraState(npc, inDialog, deltaTime);
    if (inDialog || g_dialogBlend > 0.0f) {
        g_lookWeight = 0.0f;
        if (inDialog)
            return;
    }

    // Detect when a document/book/map screen is open:
    // While in BS_STAND without menu, inventory, dialogue, or pause,
    // Gothic normally calls oCAIHuman::PC_Turnings every single frame.
    // When a document view opens on screen, PC_Turnings stops being called
    // while the hero stays in BS_STAND.
    ++g_framesWithoutTurnings;
    if (!MenuOwnsMouse() && !inDialog && !inInventory &&
        !npc->IsDead() && npc->interactMob == nullptr &&
        npc->GetWeaponMode() == Gothic_II_Addon::NPC_WEAPON_NONE &&
        npc->GetBodyState() == Gothic_II_Addon::BS_STAND &&
        g_framesWithoutTurnings >= 2)
    {
        g_documentScreenActive = true;
    }
    else if (MenuOwnsMouse() || inDialog || inInventory ||
        npc->GetBodyState() != Gothic_II_Addon::BS_STAND)
    {
        g_documentScreenActive = false;
    }

    const bool inMapView = MapDocumentIsOpen();
    const bool inDocument = DocumentIsOpen(npc);
    if (inMapView) {
        g_freeYawDegrees = 0.0f;
        g_freeYawSmoothed = 0.0f;
    }

    if (ViewIsPaused(npc)) {
        g_lookKeyState = 0.0f;
        return;
    }
    if (!Gothic_II_Addon::zinput)
        return;

    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseWheel = 0.0f;
    Gothic_II_Addon::zinput->GetMousePos(mouseX, mouseY, mouseWheel);

    const bool lookTarget =
        !inDialog && !inInventory && !inDocument &&
        LookKeyDown() && PlayerIsRunning(npc);
    if (deltaTime <= 0.0f) {
        g_lookWeight = lookTarget ? 1.0f : 0.0f;
    }
    else {
        const float lookAlpha = 1.0f - std::exp(-deltaTime / kLookStateTime);
        g_lookWeight += ((lookTarget ? 1.0f : 0.0f) - g_lookWeight) * lookAlpha;
        if (g_lookWeight < 1e-3f)
            g_lookWeight = 0.0f;
    }

    const bool moving = PlayerIsMoving();
    const int bodyState = npc->GetBodyState();
    const bool pickup = bodyState == Gothic_II_Addon::BS_TAKEITEM;
    const bool interfacePause = Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->IsOnPause();
    const bool inCombat = PlayerIsInCombat(npc, deltaTime);

    // Free look is unlocked in:
    // - Dialogue (both while speaking and while silent/waiting for choice)
    // - Inventory
    // - Reading documents / books / maps
    // - Any non-blacklisted state (mobsi, sitting, casting, etc.)
    // - Holding R at rest outside combat
    // Free look stays locked during combat (with sticky hold across hit frames)
    // or during normal locomotion/pickup.
    const bool freeLookBlacklisted = inDialog || inCombat ||
        (!inInventory && !inDocument && !interfacePause &&
         (BodyStateIsLocomotion(bodyState) || pickup));
    const bool manualLook = LookKeyDown() && !moving && !inCombat &&
        !inDialog && !npc->IsDead();
    const bool freeLook = !inDialog && g_lookWeight <= 0.0f &&
        (manualLook || !freeLookBlacklisted);

    // Sensitivity rules:
    // - Normal mode (body-coupled): pitch = 0.80x (-20%).
    // - Free-look / overview modes (including inventory, dialogue, documents,
    //   mobsi, manual look): both pitch and yaw = 0.70x (-30%), with NO
    //   artificial inventory slowdown!
    const float pitchScale = freeLook ? kFreeLookScale : kNormalPitchScale;
    float next = g_pitchDegrees + mouseY * kMouseDegreesPerUnit * pitchScale;
    if (next < kPitchMinDegrees) next = kPitchMinDegrees;
    if (next > kPitchMaxDegrees) next = kPitchMaxDegrees;
    g_pitchDegrees = next;

    if (freeLook) {
        float yaw =
            g_freeYawDegrees - mouseX * kMouseDegreesPerUnit * kFreeLookScale;
        if (yaw < -kFreeYawMaxDegrees) yaw = -kFreeYawMaxDegrees;
        if (yaw > kFreeYawMaxDegrees) yaw = kFreeYawMaxDegrees;
        g_freeYawDegrees = yaw;
    }
    else if (g_freeYawDegrees != 0.0f && deltaTime > 0.0f) {
        const float step = kFreeYawReturnSpeed * deltaTime;
        if (g_freeYawDegrees > 0.0f)
            g_freeYawDegrees = g_freeYawDegrees > step
                ? g_freeYawDegrees - step : 0.0f;
        else
            g_freeYawDegrees = g_freeYawDegrees < -step
                ? g_freeYawDegrees + step : 0.0f;
    }

    if (deltaTime <= 0.0f) {
        g_freeYawSmoothed = g_freeYawDegrees;
    }
    else {
        const float freeAlpha =
            1.0f - std::exp(-deltaTime / kFreeYawSmoothTime);
        g_freeYawSmoothed +=
            (g_freeYawDegrees - g_freeYawSmoothed) * freeAlpha;
        if (g_freeYawDegrees == 0.0f &&
            std::fabs(g_freeYawSmoothed) < 0.01f)
            g_freeYawSmoothed = 0.0f;
    }
}

static float ComputeNeckFactor() {
    const float range = kNeckForwardFullPitch - kNeckForwardStartPitch;
    float linear = (g_pitchDegrees - kNeckForwardStartPitch) / range;
    if (linear < 0.0f) linear = 0.0f;
    if (linear > 1.0f) linear = 1.0f;
    return linear * linear * (3.0f - 2.0f * linear);
}

// ---------------------------------------------------------------------------
// Near clip plane & Field of view
// ---------------------------------------------------------------------------
struct NearClipState {
    Gothic_II_Addon::zCCamera* camera = nullptr;
    float original = 0.0f;
};
static NearClipState g_nearClip;

static void SetNearClip(Gothic_II_Addon::zCCamera* camera, float z) {
    camera->nearClipZ = z;
    camera->UpdateProjectionMatrix();
    camera->SetUpFrustum();
}

static void RestoreNearClip() {
    if (g_nearClip.camera && Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->camera == g_nearClip.camera)
        SetNearClip(g_nearClip.camera, g_nearClip.original);
    g_nearClip = NearClipState();
}

static void UpdateNearClip(bool apply) {
    if (!apply || !g_nearClipEnabled) {
        RestoreNearClip();
        return;
    }
    Gothic_II_Addon::zCCamera* camera =
        Gothic_II_Addon::ogame ? Gothic_II_Addon::ogame->camera : nullptr;
    if (!camera)
        return;
    if (g_nearClip.camera != camera) {
        RestoreNearClip();
        g_nearClip.original = camera->nearClipZ;
        g_nearClip.camera = camera;
    }
    if (camera->nearClipZ != g_nearClipZ)
        SetNearClip(camera, g_nearClipZ);
}

struct FovState {
    Gothic_II_Addon::zCCamera* camera = nullptr;
    float originalH = 0.0f;
    float originalV = 0.0f;
};
static FovState g_fov;

static void RestoreFov() {
    if (g_fov.camera &&
        Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->camera == g_fov.camera)
        g_fov.camera->SetFOV(g_fov.originalH, g_fov.originalV);
    g_fov = FovState();
}

static void UpdateFov(bool apply) {
    if (!apply) {
        RestoreFov();
        return;
    }
    Gothic_II_Addon::zCCamera* camera =
        Gothic_II_Addon::ogame ? Gothic_II_Addon::ogame->camera : nullptr;
    if (!camera)
        return;

    if (g_fov.camera != camera) {
        RestoreFov();
        camera->GetFOV(g_fov.originalH, g_fov.originalV);
        if (!std::isfinite(g_fov.originalH) || !std::isfinite(g_fov.originalV)) {
            g_fov = FovState();
            return;
        }
        g_fov.camera = camera;
    }

    const float dialogZoomWeight = (apply && Gothic_II_Addon::player)
        ? SmoothStep01(g_dialogBlend)
        : 0.0f;
    const float zoomScale = 1.0f + (kDialogZoomFactor - 1.0f) * dialogZoomWeight;
    const float width = camera->vpData.xdimFloat;
    const float height = camera->vpData.ydimFloat;
    const float aspect = (width > 0.0f && height > 0.0f) ? width / height : 4.0f / 3.0f;
    const float baseH = g_horizontalFovDegrees / zoomScale;
    const float targetH = baseH < 5.0f ? 5.0f : baseH;
    const float targetV = 2.0f *
        std::atan(std::tan(targetH * 0.5f * kPiValue / 180.0f) / aspect) *
        180.0f / kPiValue;

    float currentH = 0.0f;
    float currentV = 0.0f;
    camera->GetFOV(currentH, currentV);
    if (std::fabs(currentH - targetH) > kFovToleranceDegrees ||
        std::fabs(currentV - targetV) > kFovToleranceDegrees)
        camera->SetFOV(targetH, targetV);
}

// ---------------------------------------------------------------------------
// Head visibility & hierarchy helpers (strictly BIP01 HEAD + child bones)
// ---------------------------------------------------------------------------
struct HeadState {
    Gothic_II_Addon::zCModel* model = nullptr;
    Gothic_II_Addon::zCModelNodeInst* node = nullptr;
    Gothic_II_Addon::zCModelNodeInst* rootNode = nullptr;
    Gothic_II_Addon::zCModelNodeInst* yawBones[kMobsiParentCount] = {};
    bool yawBoneFlip[kMobsiParentCount] = {};
    bool yawBoneFlipValid[kMobsiParentCount] = {};
    Gothic_II_Addon::zCVisual* savedVisual = nullptr;
};
static HeadState g_head;

static bool NormalizeHorizontal(Gothic_II_Addon::zVEC3& direction) {
    direction[VY] = 0.0f;
    const float length = std::sqrt(
        direction[VX] * direction[VX] + direction[VZ] * direction[VZ]);
    if (length < 0.2f)
        return false;
    direction[VX] /= length;
    direction[VZ] /= length;
    return true;
}

static bool RootYawForward(
    Gothic_II_Addon::oCNpc* npc,
    Gothic_II_Addon::zVEC3& forward)
{
    if (!g_head.rootNode)
        return false;
    const Gothic_II_Addon::zVEC3 at =
        npc->GetTrafoModelNodeToWorld(g_head.rootNode).GetAtVector();
    forward = Gothic_II_Addon::zVEC3(at[VZ], 0.0f, -at[VX]);
    return NormalizeHorizontal(forward);
}

struct HiddenAttachment {
    Gothic_II_Addon::zCVob* vob;
    bool originalVisibility;
};
static std::vector<HiddenAttachment> g_hiddenAttachments;

static void ReleaseSavedHeadVisual() {
    if (g_head.savedVisual)
        g_head.savedVisual->Release();
    g_head.savedVisual = nullptr;
}

static void RestoreHiddenAttachments() {
    for (const HiddenAttachment& hidden : g_hiddenAttachments) {
        hidden.vob->showVisual = hidden.originalVisibility ? 1 : 0;
        hidden.vob->Release();
    }
    g_hiddenAttachments.clear();
}

static bool IsNodeAtOrBelow(
    Gothic_II_Addon::zCModelNodeInst* candidate,
    Gothic_II_Addon::zCModelNodeInst* ancestor)
{
    if (!candidate || !ancestor)
        return false;
    for (int depth = 0; candidate && depth < 128; ++depth) {
        if (candidate == ancestor)
            return true;
        candidate = candidate->parentNode;
    }
    return false;
}

static bool IsHeadSubtreeNode(Gothic_II_Addon::zCModelNodeInst* node) {
    return node && g_head.node && IsNodeAtOrBelow(node, g_head.node);
}

static Gothic_II_Addon::zCModel::zTMdl_NodeVobAttachment* FindAttachment(
    Gothic_II_Addon::zCModel* model,
    Gothic_II_Addon::zCVob* vob)
{
    const int count = model->attachedVobList.GetNumInList();
    for (int index = 0; index < count; ++index) {
        Gothic_II_Addon::zCModel::zTMdl_NodeVobAttachment& attachment =
            model->attachedVobList[index];
        if (attachment.vob == vob)
            return &attachment;
    }
    return nullptr;
}

static void HideHeadAttachments(Gothic_II_Addon::zCModel* model) {
    for (size_t index = 0; index < g_hiddenAttachments.size();) {
        HiddenAttachment& hidden = g_hiddenAttachments[index];
        Gothic_II_Addon::zCModel::zTMdl_NodeVobAttachment* attachment =
            FindAttachment(model, hidden.vob);
        if (attachment && IsHeadSubtreeNode(attachment->mnode)) {
            ++index;
            continue;
        }
        hidden.vob->showVisual = hidden.originalVisibility ? 1 : 0;
        hidden.vob->Release();
        g_hiddenAttachments.erase(g_hiddenAttachments.begin() + index);
    }

    const int count = model->attachedVobList.GetNumInList();
    for (int index = 0; index < count; ++index) {
        Gothic_II_Addon::zCModel::zTMdl_NodeVobAttachment& attachment =
            model->attachedVobList[index];
        if (!attachment.vob || !IsHeadSubtreeNode(attachment.mnode))
            continue;

        bool known = false;
        for (const HiddenAttachment& hidden : g_hiddenAttachments) {
            if (hidden.vob == attachment.vob) {
                known = true;
                break;
            }
        }
        if (!known) {
            g_hiddenAttachments.push_back(
                { attachment.vob, attachment.vob->showVisual != 0 });
            attachment.vob->AddRef();
        }
        attachment.vob->showVisual = 0;
    }
}

static void ResetHeadState() {
    RestoreFov();
    RestoreNearClip();
    RestoreHiddenAttachments();
    ReleaseSavedHeadVisual();
    g_head = HeadState();
}

static void RefreshMobsiParentNodes(
    Gothic_II_Addon::zCModel* model,
    Gothic_II_Addon::oCNpc* npc)
{
    for (int index = 0; index < kMobsiParentCount; ++index) {
        g_head.yawBones[index] = nullptr;
        g_head.yawBoneFlip[index] = false;
        g_head.yawBoneFlipValid[index] = false;
    }
    if (!model)
        return;
    for (int index = 0; index < kMobsiParentCount; ++index) {
        Gothic_II_Addon::zSTRING name(kMobsiParentNames[index]);
        g_head.yawBones[index] = model->SearchNode(name);
    }

    if (!npc || npc->interactMob)
        return;
    Gothic_II_Addon::zVEC3 rootForward;
    if (!RootYawForward(npc, rootForward))
        return;
    for (int index = 1; index < kMobsiParentCount; ++index) {
        Gothic_II_Addon::zCModelNodeInst* node = g_head.yawBones[index];
        if (!node)
            continue;
        const Gothic_II_Addon::zVEC3 at =
            npc->GetTrafoModelNodeToWorld(node).GetAtVector();
        Gothic_II_Addon::zVEC3 forward(at[VX], 0.0f, at[VZ]);
        if (!NormalizeHorizontal(forward))
            continue;
        const float dot =
            forward[VX] * rootForward[VX] +
            forward[VZ] * rootForward[VZ];
        if (std::fabs(dot) < kYawBoneSignMinimum)
            continue;
        g_head.yawBoneFlip[index] = dot < 0.0f;
        g_head.yawBoneFlipValid[index] = true;
    }
}

static void UpdateHeadVisibility(bool hide, Gothic_II_Addon::oCNpc* npc) {
    Gothic_II_Addon::zCModel* model = npc ? npc->GetModel() : nullptr;
    if (model && model == g_head.model && g_head.node) {
        bool found = false;
        for (int i = 0; i < model->nodeList.GetNum(); ++i)
            if (model->nodeList[i] == g_head.node) { found = true; break; }
        if (!found) ResetHeadState();
    }
    if (model != g_head.model) {
        ResetHeadState();
        g_head.model = model;
        if (model) {
            Gothic_II_Addon::zSTRING headName("BIP01 HEAD");
            g_head.node = model->SearchNode(headName);
            if (!g_head.node && zoptions) {
                zSTRING other = zoptions->ReadString("zFirtsPerson", "FPAltHead", "HEAD");
                if (other.ToChar() && *other.ToChar()) g_head.node = model->SearchNode(other);
            }
            Gothic_II_Addon::zSTRING rootName("BIP01");
            g_head.rootNode = model->SearchNode(rootName);
            RefreshMobsiParentNodes(model, npc);
        }
    }
    if (!g_head.model || !g_head.node)
        return;

    if (hide) {
        Gothic_II_Addon::zCVisual* current = g_head.node->nodeVisual;
        if (current) {
            if (current != g_head.savedVisual) {
                current->AddRef();
                ReleaseSavedHeadVisual();
                g_head.savedVisual = current;
            }
            g_head.model->SetNodeVisual(g_head.node, nullptr, 0);
        }
        HideHeadAttachments(g_head.model);
    }
    else {
        if (g_head.savedVisual) {
            if (g_head.node->nodeVisual == nullptr)
                g_head.model->SetNodeVisual(g_head.node, g_head.savedVisual, 0);
            ReleaseSavedHeadVisual();
        }
        RestoreHiddenAttachments();
    }
}

// ---------------------------------------------------------------------------
// Camera binding
// ---------------------------------------------------------------------------
static bool CanBindHeadCamera(
    Gothic_II_Addon::zCAICamera* camera,
    Gothic_II_Addon::zCVob* hostVob)
{
    if (!g_nativeFirstPersonActive || !camera || !Gothic_II_Addon::player)
        return false;
    if (camera != Gothic_II_Addon::zCAICamera::current)
        return false;
    if (camera->camVob != hostVob || !camera->camVob)
        return false;
    if (camera->target != Gothic_II_Addon::player &&
        !DialogIsActive(Gothic_II_Addon::player))
        return false;
    if (camera->inCutsceneMode || camera->dialogCam != nullptr)
        return false;
    const char* mode = camera->curcammode.ToChar();
    if (!mode || std::strcmp(mode, "CAMMODFIRSTPERSON") != 0)
        return false;
    return true;
}

struct BodyAlphaState {
    Gothic_II_Addon::oCNpc* npc = nullptr;
    int savedShowVisual = 0;
    int savedAlphaEnabled = 0;
    float savedAlpha = 1.0f;
    int savedModelVisible = 0;
    int savedHandsOnly = 0;
};
static BodyAlphaState g_bodyAlpha;

static void ForceBodyVisible(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return;
    npc->showVisual = 1;
    npc->visualAlphaEnabled = 0;
    npc->visualAlpha = 1.0f;
    Gothic_II_Addon::zCModel* model = npc->GetModel();
    if (model) {
        model->isVisible = 1;
        model->m_bDrawHandVisualsOnly = 0;
    }
}

static void UpdateBodyAlpha(bool bind, Gothic_II_Addon::oCNpc* npc) {
    if (bind && npc) {
        if (g_bodyAlpha.npc != npc) {
            g_bodyAlpha.npc = npc;
            g_bodyAlpha.savedShowVisual = npc->showVisual ? 1 : 0;
            g_bodyAlpha.savedAlphaEnabled = npc->visualAlphaEnabled ? 1 : 0;
            g_bodyAlpha.savedAlpha = npc->visualAlpha;
            Gothic_II_Addon::zCModel* model = npc->GetModel();
            g_bodyAlpha.savedModelVisible =
                (model && model->isVisible) ? 1 : 0;
            g_bodyAlpha.savedHandsOnly =
                (model && model->m_bDrawHandVisualsOnly) ? 1 : 0;
        }
        ForceBodyVisible(npc);
        return;
    }
    if (g_bodyAlpha.npc) {
        if (g_bodyAlpha.npc == npc) {
            npc->showVisual = g_bodyAlpha.savedShowVisual ? 1 : 0;
            npc->visualAlphaEnabled =
                g_bodyAlpha.savedAlphaEnabled ? 1 : 0;
            npc->visualAlpha = g_bodyAlpha.savedAlpha;
            Gothic_II_Addon::zCModel* model = npc->GetModel();
            if (model) {
                model->isVisible = g_bodyAlpha.savedModelVisible ? 1 : 0;
                model->m_bDrawHandVisualsOnly =
                    g_bodyAlpha.savedHandsOnly ? 1 : 0;
            }
        }
        g_bodyAlpha.npc = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Render-time BSP camera resample + soft-skin head-subtree culling (G2A)
// ---------------------------------------------------------------------------
struct FpPose {
    oCNpc* owner = nullptr;
    zCVob* host = nullptr;
    zMAT4 basis;
    zVEC3 offset, sampledHead;
};
static FpPose g_fpPose;
static bool g_fpLate = true;
static float g_fpHeadWeightThreshold = 0.5f;
static bool g_fpCullHeadSubtree = true;

struct FpStats {
    int frames = 0, bound = 0, bsp = 0, skins = 0, rejected = 0, allSkins = 0;
    int faces = 0, cut = 0, ai = 0;
    float ms = 0, head = 0, before = 0, view = 0, after = 0;
    unsigned long started = 0;
};
static FpStats g_fpStats;
static void FpPeak(float& peak, float sample) {
    if (sample > peak) peak = sample;
}
static bool FpFinite(const zVEC3& v) {
    return std::isfinite(v[VX]) && std::isfinite(v[VY]) && std::isfinite(v[VZ]);
}
static int FpNodeIndex(zCModel* model, zCModelNodeInst* node) {
    if (model && node) {
        for (int i = 0; i < model->nodeList.GetNum(); ++i)
            if (model->nodeList[i] == node) return i;
    }
    return -1;
}
static bool FpBound(zCCamera& cam, oCNpc* npc) {
    return npc && g_fpPose.owner == npc && player == npc && ogame &&
        ogame->camera == &cam && g_fpPose.host && cam.connectedVob == g_fpPose.host &&
        CanBindHeadCamera(zCAICamera::current, g_fpPose.host) &&
        g_head.model && npc->GetModel() == g_head.model &&
        FpNodeIndex(g_head.model, g_head.node) >= 0;
}

static void FpResample(zCCamera& cam, oCNpc* npc, bool atBsp) {
    const zVEC3 head = npc->GetTrafoModelNodeToWorld(g_head.node).GetTranslation();
    const zVEC3 eye = head + g_fpPose.offset;
    if (!FpFinite(eye)) return;
    zCVob* vob = g_fpPose.host;
    const float gap = eye.Distance(vob->trafoObjToWorld.GetTranslation());
    const float viewGap = atBsp ? (cam.trafoView * eye).Length() : 0.0f;
    if (g_monitorEnabled) {
        FpPeak(g_fpStats.head, head.Distance(g_fpPose.sampledHead));
        FpPeak(g_fpStats.before, gap);
        FpPeak(g_fpStats.view, viewGap);
    }
    if (!g_fpLate || cam.tremorToggle || vob->isInMovementMode != zCVob::zVOB_MOVE_MODE_NOTINBLOCK)
        return;
    zMAT4 desired = g_fpPose.basis;
    desired.SetTranslation(eye);
    if (gap > 0.02f) vob->SetTrafoObjToWorld(desired);
    if (atBsp && (gap > 0.02f || viewGap > 0.05f)) {
        cam.SetTransform(zCAM_TRAFO_VIEW, desired.InverseLinTrafo());
        cam.Activate();
        cam.SetUpFrustum();
    }
    if (g_monitorEnabled && atBsp)
        FpPeak(g_fpStats.after, (cam.trafoView * eye).Length());
}

using FpBspFn = void(__fastcall*)(zCBspTree*, void*);
static CInvoke<FpBspFn>* g_fpBspHook = nullptr;
static void __fastcall FpBspRender(zCBspTree* tree, void* edx) {
    if (g_nativeFirstPersonActive && ogame && ogame->camera &&
        zCCamera::activeCam == ogame->camera && player && player->GetHomeWorld() &&
        tree == &player->GetHomeWorld()->bspTree && FpBound(*ogame->camera, player)) {
        if (g_monitorEnabled) ++g_fpStats.bsp;
        FpResample(*ogame->camera, player, true);
    }
    static_cast<FpBspFn>(*g_fpBspHook)(tree, edx);
}

using FpSkinFn = int(__fastcall*)(zCMeshSoftSkin*, zTRenderContext&,
    const zCArray<zMAT4*>&, zCRenderLightContainer*, float);
static CInvoke<FpSkinFn>* g_fpSkinHook = nullptr;
static_assert(sizeof(zCMeshSoftSkin::zTWeightEntry) == 17, "G2A packed weights");
static_assert(sizeof(zTPMTriangle) == 6 && sizeof(int) == 4, "G2A mesh layout");

struct FpVertex { float head; };
struct FpSwap {
    zCArrayAdapt<zTPMTriangle>* list;
    zTPMTriangle* saved;
    int count;
    size_t first;
};
struct FpScratch {
    std::vector<FpVertex> vertices;
    std::vector<zTPMTriangle> indices;
    std::vector<FpSwap> swaps;
};
static FpScratch g_fpScratch;
static bool g_fpBusy = false;

static bool FpSkinHeadWeights(zCMeshSoftSkin& skin, zCModel& model,
    const zCArray<zMAT4*>& bones, FpScratch& tmp)
{
    const int n = skin.posList.GetNum(), count = bones.GetNum();
    if (n <= 0 || n > 65536 || !skin.vertWeightStream || !bones.GetArray() || !g_head.node)
        return false;
    const int limit = count < 256 ? count : 256;
    bool headSubtreeBone[256] = {};
    for (int i = 0; i < limit && i < model.nodeList.GetNum(); ++i)
        headSubtreeBone[i] = IsHeadSubtreeNode(model.nodeList[i]);

    unsigned char* saved = skin.iterator;
    int bytes = skin.GetVertWeightStreamSize();
    skin.iterator = saved;
    if (bytes < 4 * n || bytes > 64 * 1024 * 1024) return false;
    const unsigned char* p = skin.vertWeightStream;
    tmp.vertices.resize(n);
    for (int v = 0; v < n; ++v) {
        if (bytes < 4) return false;
        int num;
        std::memcpy(&num, p, 4); p += 4; bytes -= 4;
        if (num < 1 || num > 256 || num > bytes / 17) return false;
        float head = 0.0f, total = 0.0f;
        for (int j = 0; j < num; ++j, p += 17, bytes -= 17) {
            float f[4];
            std::memcpy(f, p, sizeof(f));
            const int id = p[16];
            if (id >= limit || id >= model.nodeList.GetNum() || !bones[id] ||
                !(f[0] >= 0.0f && f[0] <= 1.001f)) return false;
            if (headSubtreeBone[id]) head += f[0];
            total += f[0];
        }
        if (!(total > 0.001f)) return false;
        tmp.vertices[v].head = head / total;
    }
    return true;
}

static bool FpBuildMask(zCMeshSoftSkin& skin, FpScratch& tmp) {
    tmp.swaps.clear();
    tmp.indices.clear();
    if (!skin.subMeshList || skin.numSubMeshes < 1 || skin.numSubMeshes > 1024)
        return false;
    int cut = 0;
    for (int s = 0; s < skin.numSubMeshes; ++s) {
        auto& sub = skin.subMeshList[s];
        const int nt = sub.triList.GetNum(), nw = sub.wedgeList.GetNum();
        if (nt == 0) continue;
        if (nt < 0 || nt > 1000000 || tmp.indices.size() + nt > 1000000u ||
            nw < 1 || !sub.triList.GetArray() || !sub.wedgeList.GetArray()) return false;
        const size_t start = tmp.indices.size();
        const int oldCut = cut;
        tmp.indices.resize(start + nt);
        for (int t = 0; t < nt; ++t) {
            zTPMTriangle& tri = tmp.indices[start + t];
            tri = sub.triList[t];
            const FpVertex* v[3];
            for (int j = 0; j < 3; ++j) {
                if (tri.wedge[j] >= nw) return false;
                const size_t pos = sub.wedgeList[tri.wedge[j]].position;
                if (pos >= tmp.vertices.size()) return false;
                v[j] = &tmp.vertices[pos];
            }
            const bool boundToHeadSubtree =
                v[0]->head >= g_fpHeadWeightThreshold &&
                v[1]->head >= g_fpHeadWeightThreshold &&
                v[2]->head >= g_fpHeadWeightThreshold;
            if (boundToHeadSubtree) {
                tri.wedge[2] = tri.wedge[1] = tri.wedge[0];
                ++cut;
            }
        }
        if (cut != oldCut)
            tmp.swaps.push_back({ &sub.triList, sub.triList.GetArray(), nt, start });
    }
    if (g_monitorEnabled) {
        g_fpStats.cut += cut;
        g_fpStats.faces += static_cast<int>(tmp.indices.size());
    }
    return true;
}

struct FpIndexScope {
    FpScratch& tmp;
    explicit FpIndexScope(FpScratch& storage) : tmp(storage) {
        for (const FpSwap& item : tmp.swaps)
            item.list->SetArray(tmp.indices.data() + item.first, item.count);
    }
    ~FpIndexScope() {
        for (const FpSwap& item : tmp.swaps)
            item.list->SetArray(item.saved, item.count);
    }
};
struct FpBusyScope {
    FpBusyScope() { g_fpBusy = true; }
    ~FpBusyScope() { g_fpBusy = false; }
};
static int __fastcall FpDrawSkin(zCMeshSoftSkin* skin, zTRenderContext& ctx,
    const zCArray<zMAT4*>& bones, zCRenderLightContainer* lights, float amount)
{
    const FpSkinFn draw = static_cast<FpSkinFn>(*g_fpSkinHook);
    if (g_monitorEnabled) ++g_fpStats.allSkins;
    if (!g_fpCullHeadSubtree || g_fpBusy || !skin || !player || ctx.vob != player ||
        !ctx.cam || !g_nativeFirstPersonActive || !FpBound(*ctx.cam, player) ||
        (ctx.world && ctx.world != player->GetHomeWorld()))
        return draw(skin, ctx, bones, lights, amount);
    if (g_monitorEnabled) ++g_fpStats.skins;
    FpBusyScope busy;
    FpScratch& tmp = g_fpScratch;
    bool ok = false;
    try {
        ok = FpSkinHeadWeights(*skin, *g_head.model, bones, tmp) && FpBuildMask(*skin, tmp);
    } catch (...) { ok = false; }
    if (!ok) {
        if (g_monitorEnabled) ++g_fpStats.rejected;
        return draw(skin, ctx, bones, lights, amount);
    }
    FpIndexScope mask(tmp);
    return draw(skin, ctx, bones, lights, amount);
}

template<class Fn>
static void FpAttach(CInvoke<Fn>*& hook, uintptr_t addr, Fn replacement) {
    hook = new CInvoke<Fn>(reinterpret_cast<void*>(addr),
        reinterpret_cast<void*>(replacement), IVK_NORMAL);
    if (!CCallBack::IsHooked(const_cast<THookInfo&>(hook->GetHookInfo()))) {
        delete hook;
        hook = nullptr;
    }
}
static void FpInstall() {
    if (g_fpLate) FpAttach(g_fpBspHook, 0x00530080u, &FpBspRender);
    if (g_fpCullHeadSubtree) FpAttach(g_fpSkinHook, 0x005CEEA0u, &FpDrawSkin);
    char line[224];
    std::snprintf(line, sizeof(line),
        "[FP] late=%d bspHook=%d skinHook=%d cullHead=%d thresh=%.2f\n",
        int(g_fpLate), int(g_fpBspHook != nullptr), int(g_fpSkinHook != nullptr),
        int(g_fpCullHeadSubtree), g_fpHeadWeightThreshold);
    WriteMonitorLine(line);
}
static void FpReport() {
    FpStats& st = g_fpStats;
    if (!g_monitorEnabled) { st = FpStats(); return; }
    const unsigned long now = ::GetTickCount();
    if (!st.started) st.started = now;
    if (now - st.started < 500) return;
    char line[384];
    std::snprintf(line, sizeof(line),
        "[FP] msMax=%.1f ai=%d frames=%d bound=%d bsp=%d headDeltaMax=%.2f "
        "vobErrMax=%.2f viewErrMax=%.2f postErrMax=%.2f "
        "allSkins=%d skins=%d rejected=%d cut=%d/%d\n",
        st.ms, st.ai, st.frames, st.bound, st.bsp, st.head, st.before,
        st.view, st.after, st.allSkins, st.skins, st.rejected, st.cut, st.faces);
    WriteMonitorLine(line);
    st = FpStats(); st.started = now;
}

using WorldRenderFunction =
    void(__fastcall*)(Gothic_II_Addon::zCWorld*, void*, Gothic_II_Addon::zCCamera&);
static CInvoke<WorldRenderFunction>* g_worldRenderHook = nullptr;
static const uint32 kWorldRenderAddress = 0x00621700; // zCWorld::Render(zCCamera&)

static void __fastcall Hooked_zCWorld_Render(
    Gothic_II_Addon::zCWorld* self,
    void* ignoredEdx,
    Gothic_II_Addon::zCCamera& camera)
{
    if (!g_worldRenderHook)
        return;
    WorldRenderFunction original =
        static_cast<WorldRenderFunction>(*g_worldRenderHook);
    if (!original)
        return;

    Gothic_II_Addon::oCNpc* npc = Gothic_II_Addon::player;
    if (!g_nativeFirstPersonActive || !npc || !ogame || &camera != ogame->camera ||
        self != npc->GetHomeWorld()) {
        original(self, ignoredEdx, camera);
        return;
    }
    if (g_monitorEnabled) {
        ++g_fpStats.frames;
        if (ztimer) FpPeak(g_fpStats.ms, ztimer->frameTimeFloat);
    }
    if (FpBound(camera, npc)) {
        if (g_monitorEnabled) ++g_fpStats.bound;
        FpResample(camera, npc, false);
    }
    if (!CanBindHeadCamera(zCAICamera::current, camera.connectedVob)) {
        original(self, ignoredEdx, camera);
        return;
    }

    const int showVisual = npc->showVisual ? 1 : 0;
    const int alphaEnabled = npc->visualAlphaEnabled ? 1 : 0;
    const float alpha = npc->visualAlpha;
    Gothic_II_Addon::zCModel* model = npc->GetModel();
    const int modelVisible = (model && model->isVisible) ? 1 : 0;
    const int handsOnly = (model && model->m_bDrawHandVisualsOnly) ? 1 : 0;

    ForceBodyVisible(npc);
    original(self, ignoredEdx, camera);
    if (player != npc) return;
    npc->showVisual = showVisual;
    npc->visualAlphaEnabled = alphaEnabled ? 1 : 0;
    npc->visualAlpha = alpha;
    if (model && model == npc->GetModel()) {
        model->isVisible = modelVisible;
        model->m_bDrawHandVisualsOnly = handsOnly;
    }
}

static float YawInfluenceTarget(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceMobsi;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE ||
        g_combatLockHoldTimer > 0.0f)
        return kYawInfluenceCombat;
    return g_yawInfluenceMovement;
}

static float YawInfluenceTime(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceTime;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE ||
        g_combatLockHoldTimer > 0.0f)
        return kYawInfluenceTime;
    return kYawInfluenceMovementTime;
}

static bool BoneYawForward(
    Gothic_II_Addon::oCNpc* npc,
    Gothic_II_Addon::zCModelNodeInst* node,
    int index,
    Gothic_II_Addon::zVEC3& forward)
{
    if (!node)
        return false;
    if (index < 0 || index >= kMobsiParentCount)
        index = 0;
    if (index == 0 || node == g_head.rootNode)
        return RootYawForward(npc, forward);

    const Gothic_II_Addon::zVEC3 at =
        npc->GetTrafoModelNodeToWorld(node).GetAtVector();
    forward = Gothic_II_Addon::zVEC3(at[VX], 0.0f, at[VZ]);
    if (!NormalizeHorizontal(forward))
        return false;

    if (!g_head.yawBoneFlipValid[index]) {
        Gothic_II_Addon::zVEC3 rootForward;
        if (RootYawForward(npc, rootForward)) {
            const float dot =
                forward[VX] * rootForward[VX] +
                forward[VZ] * rootForward[VZ];
            if (std::fabs(dot) >= kYawBoneSignMinimum) {
                g_head.yawBoneFlip[index] = dot < 0.0f;
                g_head.yawBoneFlipValid[index] = true;
            }
        }
    }
    if (g_head.yawBoneFlip[index]) {
        forward[VX] = -forward[VX];
        forward[VZ] = -forward[VZ];
    }
    return true;
}

static float FrameDeltaTime() {
    if (Gothic_II_Addon::ztimer == nullptr)
        return 0.0f;
    const float frameTime = Gothic_II_Addon::ztimer->frameTimeFloat;
    if (!std::isfinite(frameTime) || frameTime <= 0.0f)
        return 0.0f;
    const float seconds = frameTime * kMillisecondsToSeconds;
    return seconds < kMaximumFrameTime ? seconds : kMaximumFrameTime;
}

static Gothic_II_Addon::zVEC3 ComputeCameraBasePosition(
    const Gothic_II_Addon::zVEC3& headPos)
{
    return headPos + Gothic_II_Addon::zVEC3(0.0f, g_cameraHeightOffset, 0.0f);
}

static const float kFinishLeadInVelocity = 10000.0f;

static void FinishCameraLeadIn(Gothic_II_Addon::zCAICamera* camera) {
    if (camera->veloTrans < kFinishLeadInVelocity)
        camera->veloTrans = kFinishLeadInVelocity;
    if (camera->veloRot < kFinishLeadInVelocity)
        camera->veloRot = kFinishLeadInVelocity;
}

static void ApplyHeadCamera(
    Gothic_II_Addon::zCAICamera* camera,
    Gothic_II_Addon::zCVob* hostVob)
{
    Gothic_II_Addon::oCNpc* npc = Gothic_II_Addon::player;
    if (camera != zCAICamera::current) return;
    g_fpPose.owner = nullptr;
    const bool bind = CanBindHeadCamera(camera, hostVob);

    UpdateHeadVisibility(bind, npc);
    UpdateBodyAlpha(bind, npc);
    UpdateFov(bind);
    UpdateNearClip(bind);
    if (!bind || !g_head.node) {
        g_yawValid = false;
        ResetViewState();
        return;
    }

    FinishCameraLeadIn(camera);

    const float deltaTime = FrameDeltaTime();
    UpdateViewInput(npc, deltaTime);

    Gothic_II_Addon::zVEC3 forward;
    Gothic_II_Addon::zCVob* camVob = camera->camVob;
    Gothic_II_Addon::zMAT4 cameraWorld = camVob->trafoObjToWorld;

    const Gothic_II_Addon::zMAT4 headWorld =
        npc->GetTrafoModelNodeToWorld(g_head.node);
    const Gothic_II_Addon::zVEC3 headPos = headWorld.GetTranslation();

    const bool useMobsiBone =
        npc->interactMob && g_head.yawBones[g_mobsiParent] != nullptr;
    Gothic_II_Addon::zCModelNodeInst* yawBone =
        useMobsiBone ? g_head.yawBones[g_mobsiParent] : g_head.rootNode;
    const int yawBoneIndex = useMobsiBone ? g_mobsiParent : 0;
    if (!BoneYawForward(npc, yawBone, yawBoneIndex, forward))
        forward = npc->GetAtVectorWorld();
    forward[VY] = 0.0f;
    float forwardLen = std::sqrt(
        forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
    if (forwardLen < 0.2f) {
        forward = npc->GetAtVectorWorld();
        forward[VY] = 0.0f;
        forwardLen = std::sqrt(
            forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
        if (forwardLen < 1e-6f)
            return;
    }
    forward[VX] /= forwardLen;
    forward[VZ] /= forwardLen;

    const float yawTarget = YawInfluenceTarget(npc);
    if (!g_yawValid || deltaTime <= 0.0f) {
        g_yawInfluence = yawTarget;
    }
    else {
        const float influenceAlpha =
            1.0f - std::exp(-deltaTime / YawInfluenceTime(npc));
        g_yawInfluence += (yawTarget - g_yawInfluence) * influenceAlpha;
    }
    if (g_yawInfluence < 1.0f) {
        Gothic_II_Addon::zVEC3 bodyForward = npc->GetAtVectorWorld();
        bodyForward[VY] = 0.0f;
        const float bodyLen = std::sqrt(
            bodyForward[VX] * bodyForward[VX] +
            bodyForward[VZ] * bodyForward[VZ]);
        if (bodyLen > 1e-6f) {
            const float bx = bodyForward[VX] / bodyLen;
            const float bz = bodyForward[VZ] / bodyLen;
            const float mx = bx + (forward[VX] - bx) * g_yawInfluence;
            const float mz = bz + (forward[VZ] - bz) * g_yawInfluence;
            const float mLen = std::sqrt(mx * mx + mz * mz);
            if (mLen > 1e-6f) {
                forward[VX] = mx / mLen;
                forward[VZ] = mz / mLen;
            }
        }
    }

    if (!g_yawValid || deltaTime <= 0.0f) {
        g_yawX = forward[VX];
        g_yawZ = forward[VZ];
        g_yawValid = true;
    } else {
        const float yawAlpha = 1.0f - std::exp(-deltaTime / kYawTime);
        g_yawX += (forward[VX] - g_yawX) * yawAlpha;
        g_yawZ += (forward[VZ] - g_yawZ) * yawAlpha;
    }
    const float smoothedLen = std::sqrt(g_yawX * g_yawX + g_yawZ * g_yawZ);
    if (smoothedLen < 1e-6f) {
        g_yawValid = false;
        return;
    }
    forward = Gothic_II_Addon::zVEC3(
        g_yawX / smoothedLen, 0.0f, g_yawZ / smoothedLen);

    const Gothic_II_Addon::zVEC3 basePos = ComputeCameraBasePosition(headPos);
    const float dialogBlend = SmoothStep01(g_dialogBlend);

    Gothic_II_Addon::zVEC3 fpForward = forward;
    const float viewYawDegrees =
        g_freeYawSmoothed + kLookBackYawDegrees * g_lookWeight;
    if (viewYawDegrees != 0.0f) {
        const float turn = viewYawDegrees * kPiValue / 180.0f;
        const float turnCs = std::cos(turn);
        const float turnSn = std::sin(turn);
        fpForward = Gothic_II_Addon::zVEC3(
            fpForward[VX] * turnCs - fpForward[VZ] * turnSn,
            0.0f,
            fpForward[VX] * turnSn + fpForward[VZ] * turnCs);
    }
    const float fpForwardDistance =
        g_cameraForwardOffset + g_neckForwardMaximum * ComputeNeckFactor() +
        kLookBackBackwardOffset * g_lookWeight;
    const Gothic_II_Addon::zVEC3 fpEyePos =
        basePos + fpForward * Gothic_II_Addon::zVEC3(fpForwardDistance);

    const Gothic_II_Addon::zVEC3 fpRight(fpForward[VZ], 0.0f, -fpForward[VX]);
    const float radians = g_pitchDegrees * kPiValue / 180.0f;
    const float cs = std::cos(radians);
    const float sn = std::sin(radians);
    const Gothic_II_Addon::zVEC3 fpAt(
        fpForward[VX] * cs,
        -sn,
        fpForward[VZ] * cs);
    const Gothic_II_Addon::zVEC3 fpUp(
        fpForward[VX] * sn,
        cs,
        fpForward[VZ] * sn);

    Gothic_II_Addon::zVEC3 eyePos = fpEyePos;
    Gothic_II_Addon::zVEC3 at = fpAt;
    Gothic_II_Addon::zVEC3 up = fpUp;
    Gothic_II_Addon::zVEC3 right = fpRight;
    forward = fpForward;

    if (dialogBlend > 0.0f) {
        Gothic_II_Addon::oCNpc* partner = GetDialogPartner(npc);
        if (!partner)
            partner = g_dialogPartner;

        Gothic_II_Addon::zVEC3 partnerHead;
        Gothic_II_Addon::zVEC3 aimDir = fpForward;
        if (partner && GetNpcHeadWorldPosition(partner, partnerHead)) {
            const Gothic_II_Addon::zVEC3 toPartnerHead = partnerHead - fpEyePos;
            const float dist = std::sqrt(
                toPartnerHead[VX] * toPartnerHead[VX] +
                toPartnerHead[VY] * toPartnerHead[VY] +
                toPartnerHead[VZ] * toPartnerHead[VZ]);
            if (dist > 1e-4f) {
                aimDir = Gothic_II_Addon::zVEC3(
                    toPartnerHead[VX] / dist,
                    toPartnerHead[VY] / dist,
                    toPartnerHead[VZ] / dist);
            }
        }

        Gothic_II_Addon::zVEC3 aimHoriz(aimDir[VX], 0.0f, aimDir[VZ]);
        const float ahLen = std::sqrt(
            aimHoriz[VX] * aimHoriz[VX] + aimHoriz[VZ] * aimHoriz[VZ]);
        if (ahLen > 1e-5f) {
            aimHoriz[VX] /= ahLen;
            aimHoriz[VZ] /= ahLen;
        } else {
            aimHoriz = fpForward;
        }

        const float dYawRad = g_dialogYawSmoothed * kPiValue / 180.0f;
        const float dyCs = std::cos(dYawRad);
        const float dySn = std::sin(dYawRad);
        Gothic_II_Addon::zVEC3 dlgForward(
            aimHoriz[VX] * dyCs - aimHoriz[VZ] * dySn,
            0.0f,
            aimHoriz[VX] * dySn + aimHoriz[VZ] * dyCs);
        const float dfLen = std::sqrt(
            dlgForward[VX] * dlgForward[VX] + dlgForward[VZ] * dlgForward[VZ]);
        if (dfLen > 1e-5f) {
            dlgForward[VX] /= dfLen;
            dlgForward[VZ] /= dfLen;
        } else {
            dlgForward = aimHoriz;
        }

        // Pitch in the same sign convention as normal FP camera so normals,
        // culling, and screen orientation stay completely normal.
        // Positive pitch angle points downward (-sin(pitch) in Y).
        const float aimPitchRad = -std::asin(
            aimDir[VY] < -0.95f ? -0.95f : (aimDir[VY] > 0.95f ? 0.95f : aimDir[VY]));
        const float dlgPitchRad = aimPitchRad +
            ((g_dialogPitchSmoothed + kDialogPitchDownOffsetDegrees) * kPiValue / 180.0f);
        const float dpCs = std::cos(dlgPitchRad);
        const float dpSn = std::sin(dlgPitchRad);

        const Gothic_II_Addon::zVEC3 dlgAt(
            dlgForward[VX] * dpCs,
            -dpSn,
            dlgForward[VZ] * dpCs);
        const Gothic_II_Addon::zVEC3 dlgUp(
            dlgForward[VX] * dpSn,
            dpCs,
            dlgForward[VZ] * dpSn);
        const Gothic_II_Addon::zVEC3 dlgRight(
            dlgForward[VZ],
            0.0f,
            -dlgForward[VX]);
        const Gothic_II_Addon::zVEC3 dlgEyePos =
            basePos + dlgForward * Gothic_II_Addon::zVEC3(g_cameraForwardOffset);

        const float invBlend = 1.0f - dialogBlend;
        eyePos = fpEyePos * invBlend + dlgEyePos * dialogBlend;

        Gothic_II_Addon::zVEC3 blendedAt = fpAt * invBlend + dlgAt * dialogBlend;
        const float atLen = std::sqrt(
            blendedAt[VX] * blendedAt[VX] +
            blendedAt[VY] * blendedAt[VY] +
            blendedAt[VZ] * blendedAt[VZ]);
        if (atLen > 1e-5f) {
            at = Gothic_II_Addon::zVEC3(
                blendedAt[VX] / atLen,
                blendedAt[VY] / atLen,
                blendedAt[VZ] / atLen);
        }

        Gothic_II_Addon::zVEC3 blendedUp = fpUp * invBlend + dlgUp * dialogBlend;
        const float upLen = std::sqrt(
            blendedUp[VX] * blendedUp[VX] +
            blendedUp[VY] * blendedUp[VY] +
            blendedUp[VZ] * blendedUp[VZ]);
        if (upLen > 1e-5f) {
            up = Gothic_II_Addon::zVEC3(
                blendedUp[VX] / upLen,
                blendedUp[VY] / upLen,
                blendedUp[VZ] / upLen);
        }

        Gothic_II_Addon::zVEC3 blendedHoriz(at[VX], 0.0f, at[VZ]);
        const float bhLen = std::sqrt(
            blendedHoriz[VX] * blendedHoriz[VX] + blendedHoriz[VZ] * blendedHoriz[VZ]);
        if (bhLen > 1e-5f) {
            blendedHoriz[VX] /= bhLen;
            blendedHoriz[VZ] /= bhLen;
            right = Gothic_II_Addon::zVEC3(blendedHoriz[VZ], 0.0f, -blendedHoriz[VX]);
            forward = blendedHoriz;
        } else {
            right = fpRight * invBlend + dlgRight * dialogBlend;
            forward = dlgForward;
        }
    }

    if (!FpFinite(eyePos) || !FpFinite(at) || !FpFinite(up)) return;
    cameraWorld.SetRightVector(right);
    cameraWorld.SetUpVector(up);
    cameraWorld.SetAtVector(at);
    cameraWorld.SetTranslation(eyePos);
    g_fpPose.owner = npc;
    g_fpPose.host = camVob;
    g_fpPose.basis = cameraWorld;
    g_fpPose.sampledHead = headPos;
    const float activeForwardDistance =
        (dialogBlend > 0.0f) ? g_cameraForwardOffset : fpForwardDistance;
    g_fpPose.offset = zVEC3(0.0f, g_cameraHeightOffset, 0.0f) +
        forward * zVEC3(activeForwardDistance);
    if (g_monitorEnabled) ++g_fpStats.ai;
    camVob->SetTrafoObjToWorld(cameraWorld);
}

static void __fastcall Hooked_zCAICamera_DoAI(
    Gothic_II_Addon::zCAICamera* camera,
    void* ignoredEdx,
    Gothic_II_Addon::zCVob* hostVob,
    int& state)
{
    static_cast<DoAIHookFunction>(*g_doAIHook)(camera, ignoredEdx, hostVob, state);
    ApplyHeadCamera(camera, hostVob);
}

static void InstallDoAIHook() {
    if (g_doAIHook || g_doAIHookTried)
        return;
    Gothic_II_Addon::zCAICamera* camera = Gothic_II_Addon::zCAICamera::GetCurrent();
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

static bool g_renderHookTried = false;

static void InstallRenderHook() {
    if (g_worldRenderHook || g_renderHookTried)
        return;
    g_renderHookTried = true;
    FpInstall();

    g_worldRenderHook = new CInvoke<WorldRenderFunction>(
        reinterpret_cast<void*>(static_cast<uintptr_t>(kWorldRenderAddress)),
        reinterpret_cast<void*>(&Hooked_zCWorld_Render),
        IVK_NORMAL);
    if (!CCallBack::IsHooked(const_cast<THookInfo&>(g_worldRenderHook->GetHookInfo()))) {
        delete g_worldRenderHook;
        g_worldRenderHook = nullptr;
        WriteMonitorLine("[FP] World::Render hook unavailable\n");
    }
}

// ---------------------------------------------------------------------------
// Mode switch
// ---------------------------------------------------------------------------
static void SetNativeFirstPerson(bool enabled) {
    Gothic_II_Addon::zCAICamera* camera =
        Gothic_II_Addon::zCAICamera::current;
    if (!camera) return;

    Gothic_II_Addon::zCAICamera::bCamChanges = 1;
    Gothic_II_Addon::zSTRING mode(
        enabled ? "CAMMODFIRSTPERSON" : "CAMMODNORMAL");
    camera->SetMode(mode, camera->targetVobList);
    Gothic_II_Addon::zCAICamera::bCamChanges = enabled ? 0 : 1;

    g_pitchDegrees = 0.0f;
    ResetViewState();
    g_fpPose = FpPose();
    g_yawValid = false;
    g_nativeFirstPersonActive = enabled;
    if (!enabled) {
        UpdateHeadVisibility(false, player);
        UpdateBodyAlpha(false, player);
        RestoreFov();
        RestoreNearClip();
    }
}

struct SliderSpec {
    float minimum;
    float step;
    int count;
    int defaultIndex;
};
static const SliderSpec kHeightSpec = { 8.0f, 1.0f, 7, 3 };      // 8..14, default 11
static const SliderSpec kNeckSpec = { 11.0f, 1.0f, 10, 4 };       // 11..20, default 15
static const SliderSpec kForwardSpec = { 1.0f, 1.0f, 6, 2 };      // 1..6, default 3
static const SliderSpec kFovSpec = { 100.0f, 5.0f, 9, 4 };        // 100..140, default 120
static const SliderSpec kNearSpec = { 1.0f, 1.0f, 10, 4 };        // 1..10, default 5

static float SliderValue(float normalized, const SliderSpec& spec) {
    int index = (int)(normalized * (float)spec.count + 0.5f);
    if (index < 0) index = 0;
    if (index > spec.count - 1) index = spec.count - 1;
    return spec.minimum + (float)index * spec.step;
}

static float SliderFromEntry(Gothic_II_Addon::zCOptionEntry& entry) {
    return (float)std::atof(entry.varValueTemp.ToChar());
}

static float LoadSlider(const char* key, const SliderSpec& spec) {
    const float stored = Gothic_II_Addon::zoptions->ReadReal(
        "zFirtsPerson", key,
        (float)spec.defaultIndex / (float)spec.count);
    return SliderValue(stored, spec);
}

static int ChoiceIndex(Gothic_II_Addon::zCOptionEntry& entry, int count) {
    int index = entry.varValueTemp.ToInt32();
    if (index < 0) index = 0;
    if (index > count - 1) index = count - 1;
    return index;
}

static int LoadChoice(const char* key, int count, int defaultIndex) {
    const int stored = Gothic_II_Addon::zoptions->ReadInt(
        "zFirtsPerson", key, defaultIndex);
    if (stored < 0) return 0;
    if (stored > count - 1) return count - 1;
    return stored;
}

int Change_Enabled(Gothic_II_Addon::zCOptionEntry& entry) {
    g_pluginEnabled = entry.varValueTemp.ToInt32() != 0;
    return 0;
}

int Change_CameraHeightOffset(Gothic_II_Addon::zCOptionEntry& entry) {
    g_cameraHeightOffset = SliderValue(SliderFromEntry(entry), kHeightSpec);
    return 0;
}

int Change_NeckForwardMaximum(Gothic_II_Addon::zCOptionEntry& entry) {
    g_neckForwardMaximum = SliderValue(SliderFromEntry(entry), kNeckSpec);
    return 0;
}

int Change_CameraForwardOffset(Gothic_II_Addon::zCOptionEntry& entry) {
    g_cameraForwardOffset = SliderValue(SliderFromEntry(entry), kForwardSpec);
    return 0;
}

int Change_HorizontalFovDegrees(Gothic_II_Addon::zCOptionEntry& entry) {
    g_horizontalFovDegrees = SliderValue(SliderFromEntry(entry), kFovSpec);
    return 0;
}

int Change_NearClipZ(Gothic_II_Addon::zCOptionEntry& entry) {
    g_nearClipZ = SliderValue(SliderFromEntry(entry), kNearSpec);
    g_nearClipEnabled = true;
    return 0;
}

int Change_XBipRotation(Gothic_II_Addon::zCOptionEntry& entry) {
    g_yawInfluenceMovement =
        (float)ChoiceIndex(entry, kYawInfluenceMovementSteps) * 0.1f;
    return 0;
}

int Change_XRotationMobParent(Gothic_II_Addon::zCOptionEntry& entry) {
    g_mobsiParent = ChoiceIndex(entry, kMobsiParentCount);
    g_yawValid = false;
    return 0;
}

static void ResetLoadState() {
    g_fpPose = FpPose();
    g_fpStats = FpStats();
    g_bodyAlpha = BodyAlphaState();
    g_yawValid = false;
    g_nativeFirstPersonActive = false;
    g_pitchDegrees = 0.0f;
    ResetViewState();
    ResetHeadState();
}

void Game_Entry() {}
void Game_Init() {
    g_nativeFirstPersonActive = false;
    OpenMonitorLog();

    Gothic_II_Addon::zCOption* options = Gothic_II_Addon::zoptions;
    if (!options)
        return;

    options->InsertChangeHandler("zFirtsPerson", "Enabled", Change_Enabled);
    options->InsertChangeHandler("zFirtsPerson", "kCameraHeightOffset", Change_CameraHeightOffset);
    options->InsertChangeHandler("zFirtsPerson", "kNeckForwardMaximum", Change_NeckForwardMaximum);
    options->InsertChangeHandler("zFirtsPerson", "kCameraForwardOffset", Change_CameraForwardOffset);
    options->InsertChangeHandler("zFirtsPerson", "kHorizontalFovDegrees", Change_HorizontalFovDegrees);
    options->InsertChangeHandler("zFirtsPerson", "kNearClipZ", Change_NearClipZ);
    options->InsertChangeHandler("zFirtsPerson", "XBipRotation", Change_XBipRotation);
    options->InsertChangeHandler("zFirtsPerson", "XRotationMobParent", Change_XRotationMobParent);

    g_fpLate = options->ReadInt("zFirtsPerson", "FPLateCamera", 1) != 0;
    g_fpCullHeadSubtree = options->ReadInt("zFirtsPerson", "FPCullHeadSubtree", 1) != 0;
    const int threshPct = options->ReadInt("zFirtsPerson", "FPHeadWeightPct", 50);
    const int clampedPct = threshPct < 10 ? 10 : (threshPct > 100 ? 100 : threshPct);
    g_fpHeadWeightThreshold = float(clampedPct) * 0.01f;

    g_pluginEnabled = options->ReadInt("zFirtsPerson", "Enabled", 1) != 0;
    g_cameraHeightOffset = LoadSlider("kCameraHeightOffset", kHeightSpec);
    g_neckForwardMaximum = LoadSlider("kNeckForwardMaximum", kNeckSpec);
    g_cameraForwardOffset = LoadSlider("kCameraForwardOffset", kForwardSpec);
    g_horizontalFovDegrees = LoadSlider("kHorizontalFovDegrees", kFovSpec);

    g_yawInfluenceMovement =
        (float)LoadChoice("XBipRotation", kYawInfluenceMovementSteps, 1) * 0.1f;
    g_mobsiParent = LoadChoice("XRotationMobParent", kMobsiParentCount, 0);

    g_nearClipEnabled = options->EntryExists("zFirtsPerson", "kNearClipZ") != 0;
    if (g_nearClipEnabled)
        g_nearClipZ = LoadSlider("kNearClipZ", kNearSpec);
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false);
    ResetHeadState();
    CloseMonitorLog();
}
void Game_PreLoop() {}
void Game_Loop() {
    InstallInputHooks();
    InstallDoAIHook();
    InstallRenderHook();

    g_monitorElapsedSeconds += FrameDeltaTime();
    UpdateMonitorToggle();
    FpReport();
    if (Gothic_II_Addon::ogame && Gothic_II_Addon::ogame->GetGameWorld())
        MonitorLogFrame(Gothic_II_Addon::player);

    if (g_pluginEnabled != g_nativeFirstPersonActive)
        SetNativeFirstPerson(g_pluginEnabled);
}
void Game_PostLoop() {}

void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}
void Game_LoadBegin_NewGame() { ResetLoadState(); }
void Game_LoadEnd_NewGame() {}
void Game_LoadBegin_SaveGame() { ResetLoadState(); }
void Game_LoadEnd_SaveGame() {}
void Game_LoadBegin_ChangeLevel() { ResetLoadState(); }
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
