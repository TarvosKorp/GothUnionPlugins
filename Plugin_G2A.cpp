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
// Head attachments (helmet, jaws, anything under the head) are hidden the same
// way. In addition the native G2A soft-skin pass uses a per-draw spherical
// triangle mask for integrated helmets. This is not a shader or a global clip.
// Based on zFirstPerson 3eb352e. Optional INI keys in [zFirtsPerson]:
// FPLateCamera=1, FPHeadRadius=19 (0 disables), FPHeadLift=7, FPHeadWeights=1.
// FPAltHead=HEAD is tried only if BIP01 HEAD was not found.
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
// The engine handles GAME_LOOK (R by default) entirely on its own: it switches
// the camera to CAMMODLOOK/CAMMODLOOKBACK and, on the way, locks the hero. The
// plugin owns the view in first person, so the key state is read here and the
// engine gets zero. The raw value is kept, because the plugin needs it for its
// own lookback and rest look.
using GetStateHookFunction =
    float(__fastcall*)(Gothic_II_Addon::zCInput*, void*, unsigned short);
static CInvoke<GetStateHookFunction>* g_getStateHook = nullptr;
static bool g_getStateHookTried = false;

// oCAIHuman::PC_Turnings is the gate through which the mouse turn reaches the
// body. While R is held at rest the plugin takes the mouse for a camera-only
// look, so that one call is suppressed. Everywhere else the original runs.
using PCTurningsHookFunction =
    void(__fastcall*)(Gothic_II_Addon::oCAIHuman*, void*, int);
static CInvoke<PCTurningsHookFunction>* g_pcTurningsHook = nullptr;
static bool g_pcTurningsHookTried = false;

static const uintptr_t kGetStateAddress = 0x4D4D30;
static const uintptr_t kPCTurningsAddress = 0x69A940;

// The raw GAME_LOOK state, stored by the input hook even when the engine gets
// zero. Only GAME_LOOK is stored; the first-person look key is just swallowed.
static float g_lookKeyState = 0.0f;

// ---------------------------------------------------------------------------
// Mouse look: pitch, free look and lookback
// ---------------------------------------------------------------------------
// The native first-person camera turns the pitch by 0.6 degrees per mouse
// unit. The engine turns the hero horizontally at a similar scale with the
// default sensitivity, so the same value on the vertical axis removes the
// previous threefold difference without adding another menu option. 0.2 was
// the old value and made looking up and down far slower than turning.
static const float kMouseDegreesPerUnit = 0.6f;
static const float kPitchMinDegrees = -85.0f;
static const float kPitchMaxDegrees = 85.0f;
static float g_pitchDegrees = 0.0f;

// Free look. The engine gives the mouse to the body in the states where the
// body can still turn; there the plugin must not add a second rotation, or the
// two cancel each other. Those states form a short blacklist (locomotion, the
// resting stance, combat modes, pause screens); everywhere else the body keeps
// its facing and the view is turned here on both axes. The same limit as the
// pitch keeps the view from winding around the body. As soon as the player
// moves, fights or a pause screen opens, the view returns in front of the body.
static const float kFreeYawMaxDegrees = 85.0f;
static const float kFreeYawReturnSpeed = 240.0f; // degrees per second
static const float kFreeYawSmoothTime = 0.05f;   // like the body yaw filter
static float g_freeYawDegrees = 0.0f;            // input target
static float g_freeYawSmoothed = 0.0f;           // applied to the camera

// Lookback (GAME_LOOK while running): the view glides around behind the hero
// while the key is held and back when it is released. It may pass the free
// look limit on the way; only a running hero uses it. The extra distance keeps
// the camera outside the head when it looks back through the neck.
static const float kLookBackYawDegrees = 180.0f;
static const float kLookBackBackwardOffset = 25.0f;
static const float kLookStateTime = 0.25f; // blend in/out, seconds
static float g_lookWeight = 0.0f;

// The player counts as moving while the world position changes faster than
// the idle speed. A hero who just started walking still counts as moving for
// a moment, so the state cannot flap on the first slower frames.
static const float kIdleSpeed = 4.0f;  // cm/s
static const float kMoveHoldSeconds = 0.06f;
static bool g_lastPlayerPositionValid = false;
static Gothic_II_Addon::zVEC3 g_lastPlayerPosition;
static float g_speedReleaseSeconds = 0.0f; // time since the last fast frame
static float g_playerSpeed = 0.0f;

// Menu options (section zFirtsPerson of Gothic.ini), see Plugin.d.
// The plugin is enabled right after start; the option switches the mode.
static bool g_pluginEnabled = true;

// Camera offsets. The height is applied on top of the head; the forward offset
// is along the horizontal view.
static float g_cameraHeightOffset = 11.0f;
static float g_cameraForwardOffset = 3.0f;
static float g_horizontalFovDegrees = 120.0f;

// Near clip plane. Applied only after the option is stored in Gothic.ini;
// until then the engine value is kept.
static float g_nearClipZ = 5.0f;
static bool g_nearClipEnabled = false;

// Neck compensation: while looking down between the start and full pitch, the
// camera moves forward by up to kNeckForwardMaximum (smoothstep).
static const float kNeckForwardStartPitch = 15.0f;
static const float kNeckForwardFullPitch = 75.0f;
static float g_neckForwardMaximum = 15.0f;

// The head offset is not filtered at all. The jolts were never produced by
// this camera: they came from the engine's camera lead-in (veloTrans /
// veloRot), see FinishCameraLeadIn. Damping the motion here only hid them and
// made the view feel heavy.
static const float kMillisecondsToSeconds = 0.001f;

// A 50 ms cap stretched all angular filters and overestimated speed below
// 20 FPS. Keep real elapsed time through 4 FPS; still bound a long pause.
// This is independent of the render-time positional fix.
static const float kMaximumFrameTime = 0.25f;         // seconds

// Damping time of the horizontal yaw direction, in seconds. Kept short: the
// view must respond immediately, the jolts are fixed at the source and not by
// filtering the angle. Slightly longer than before, so the animation-driven
// yaw during movement does not jitter the view. At 60 fps this is a per-frame
// factor of about 0.31.
static const float kYawTime = 0.045f;

// How much of the model bone yaw is used, by player state (1 = full bone,
// 0 = body facing only). Changes are blended over time (seconds), not switched.
// The mobsi weight is fixed, the movement weight comes from the menu option
// XBipRotation (0 = body facing only), and combat uses the body facing only,
// because the weapon direction is the body facing anyway.
static const float kYawInfluenceMobsi = 1.0f;
static const float kYawInfluenceCombat = 0.0f;
static const float kYawInfluenceTime = 0.2f; // ~95% of the change, seconds

// The bone yaw during movement is not an input: it comes from the animation
// (the root bone twists with the walk cycle), so it is blended slower than the
// other states to keep the head from swinging with every step.
static const float kYawInfluenceMovementTime = 0.5f;

// Movement weight (menu option XBipRotation), in 10% steps.
static float g_yawInfluenceMovement = 0.1f;
static const int kYawInfluenceMovementSteps = 9;  // 0..80%, step 10%

// Model bones the yaw can follow during mobsi states (menu option
// XRotationMobParent). The order is the order of the choicebox.
static const char* const kMobsiParentNames[] = {
    "BIP01", "BIP01 PELVIS", "BIP01 SPINE", "BIP01 NECK", "BIP01 HEAD"
};
static const int kMobsiParentCount =
    sizeof(kMobsiParentNames) / sizeof(kMobsiParentNames[0]);
static int g_mobsiParent = 0;             // index into kMobsiParentNames

// The child bones can point forward or backward along the body. The sign is
// only trusted when the two directions are clearly not perpendicular; a pose
// that turns the bone sideways must not lock in a wrong sign.
static const float kYawBoneSignMinimum = 0.3f;

// Horizontal FOV in first-person is set from the menu (default 120). Vertical
// FOV follows from the viewport aspect.
static const float kFovToleranceDegrees = 0.01f;
static const float kPiValue = 3.14159265358979f;

// A menu (pause, character sheet, journal) owns the mouse. The view must not
// rotate at all while one is open, on either axis.
static bool MenuOwnsMouse() {
    return Gothic_II_Addon::zCMenu::GetActive() != nullptr;
}

// The engine is fed zero for GAME_LOOK while first person owns the view, so
// the raw value has to come from the input hook, not from GetState here.
static bool LookKeyDown() {
    return g_lookKeyState > 0.5f;
}

// A dialogue is active. The engine may give the camera to its dialog camera
// (CanBindHeadCamera then releases the head), but the body state still decides
// the blacklist, so the dialogue has to be known here as well. The player's
// talk partner is the direct signal; the conversation view covers the moments
// where the partner is already cleared but the dialogue window is still up.
static bool DialogIsActive(Gothic_II_Addon::oCNpc* npc) {
    if (npc && npc->GetTalkingWith() != nullptr)
        return true;
    if (Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->array_view_visible[
            Gothic_II_Addon::oCGame::GAME_VIEW_CONVERSATION] != 0)
        return true;
    return false;
}

// The player's inventory screen. The container's own state is the reliable
// signal: during a pure inventory the hero's body state stays BS_STAND and the
// openinventory bit stays clear, so the body flags alone cannot see the screen.
// Reading a book or eating/drinking inside the inventory changes the body
// state, which is why only those cases used to rotate the view.
static bool InventoryIsOpen(Gothic_II_Addon::oCNpc* npc) {
    if (!npc)
        return false;
    if (npc->inventory2.IsOpen() != 0)
        return true;
    if (npc->openinventory != 0)
        return true;
    return npc->GetBodyState() == Gothic_II_Addon::BS_INVENTORY;
}

// Menus that own the cursor and the hero: pause, character sheet, journal,
// options, save/load. The plugin view is frozen there: no free look, no pitch,
// and the raw look key goes back to the engine, so its own pause rules stay
// exactly as in the original game. The inventory is not a menu for this
// purpose, and a dialogue must not freeze the view either, even when the
// engine implements its window as a menu.
static bool ViewIsPaused(Gothic_II_Addon::oCNpc* npc) {
    return MenuOwnsMouse() && !DialogIsActive(npc);
}

// Rebuilds the horizontal speed from the world position of this frame.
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

// The hero is running, not walking (Shift) and not sneaking. walkmode is the
// engine's own current gait, so the plugin follows the same rules the player
// sees; the movement requirement keeps a stale gait from firing at rest.
static bool PlayerIsRunning(Gothic_II_Addon::oCNpc* npc) {
    if (g_playerSpeed <= kIdleSpeed)
        return false;
    Gothic_II_Addon::oCAniCtrl_Human* anictrl = npc->GetAnictrl();
    return anictrl != nullptr &&
        anictrl->walkmode == Gothic_II_Addon::ANI_WALKMODE_RUN;
}

// ---------------------------------------------------------------------------
// Input hooks
// ---------------------------------------------------------------------------
// The engine keeps GAME_LOOK for itself and also uses it in the focus code
// (picking up items/talking), so the value is stored before it is hidden. Pause
// screens are excluded: keys may mean something there, and the plugin view is
// frozen anyway.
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
        // The native first-person head look fights the plugin camera. R is
        // GAME_LOOK, so this mostly protects custom bindings.
        if (g_nativeFirstPersonActive &&
            !ViewIsPaused(Gothic_II_Addon::player))
            return 0.0f;
    }
    return value;
}

// A body turn is suppressed only for the "look around at rest" case: the key
// is down, the hero stands still, no weapon is drawn and no menu is open. In
// every other state the engine keeps full control over the body, otherwise
// running, combat or scripted turns would break.
static void __fastcall Hooked_oCAIHuman_PC_Turnings(
    Gothic_II_Addon::oCAIHuman* self,
    void* ignoredEdx,
    int mode)
{
    if (g_nativeFirstPersonActive && self && self->npc &&
        self->npc == Gothic_II_Addon::player)
    {
        Gothic_II_Addon::oCNpc* npc = self->npc;
        if (!ViewIsPaused(npc) && LookKeyDown() &&
            g_playerSpeed <= kIdleSpeed &&
            npc->GetWeaponMode() == Gothic_II_Addon::NPC_WEAPON_NONE &&
            npc->GetTalkingWith() == nullptr && !npc->IsDead())
        {
            return;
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

// Drops every view offset that is tied to the current world.
static void ResetViewState() {
    g_freeYawDegrees = 0.0f;
    g_freeYawSmoothed = 0.0f;
    g_lookWeight = 0.0f;
    g_lastPlayerPositionValid = false;
    g_speedReleaseSeconds = kMoveHoldSeconds;
    g_playerSpeed = 0.0f;
}

// Combat and hunt stances. These stay locked even with the hands free: the
// hero still aims the body there, so the view must follow it.
static bool BodyStateIsCombat(int state) {
    switch (state) {
    case Gothic_II_Addon::BS_AIMNEAR:
    case Gothic_II_Addon::BS_AIMFAR:
    case Gothic_II_Addon::BS_HIT:
    case Gothic_II_Addon::BS_PARADE:
        return true;
    default:
        return false;
    }
}

// Standard states: idle, locomotion, jump and fall. The body is the thing that
// aims, turns and picks items up here - the "ambient" states of the game - so
// the view must stay attached to it unless R explicitly asks for a camera-only
// look. A fall (including one down the stairs that ends in a light injury) is
// still locomotion for the camera.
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

// ---------------------------------------------------------------------------
// Runtime state monitor (Home key)
// ---------------------------------------------------------------------------
// Detects the raw engine states: the body state (name + number), the full
// state flags and modifiers, the weapon mode and the interaction flags. The
// block dumps exactly these values, without any classification, into a log
// file, so the concrete states of a recorded situation can be read offline.
// Home toggles the monitor. The file sits next to the plugin (System\Autorun)
// and is truncated on every start. Only a change writes a line, so the
// per-frame polling does not flood the log; repeated identical frames are
// dropped.
static bool g_monitorEnabled = false;
static bool g_homeKeyWasDown = false;
static FILE* g_monitorFile = nullptr;
static std::string g_lastMonitorSignature;
static float g_monitorElapsedSeconds = 0.0f;

// Resolves the folder the plugin was loaded from. The module path is the only
// reliable way to find it: the process working directory is not guaranteed to
// stay on System, and the plugin lives in System\Autorun.
static bool BuildMonitorLogPath(char* out, size_t size) {
    if (!out || size == 0)
        return false;
    out[0] = '\0';

    char modulePath[MAX_PATH] = {};
    HMODULE module = nullptr;
    // Any address inside this DLL resolves the module; a data address avoids
    // the function-pointer to data-pointer cast.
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

    // Fallback: the game runs from System and the plugin from System\Autorun.
    std::snprintf(out, size, "Autorun\\zFirstPerson.log");
    return true;
}

// Opens the log once per process. Mode "w" truncates, so a new game session
// never accumulates after the old ones.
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

// Home toggles the monitor. The physical key is read with GetAsyncKeyState so
// the engine's menu key-repeat cannot fire the toggle several times during one
// hold; the edge is detected here as well.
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

// Writes one line whenever any monitored engine value changes. The signature
// carries only raw engine values, so the log is a plain state dump with no
// derived classification.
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
    // Raw camera state that decides whether the plugin camera is bound at all.
    const Gothic_II_Addon::zCAICamera* camera =
        Gothic_II_Addon::zCAICamera::current;
    const bool dialogCam = camera && camera->dialogCam != nullptr;
    const bool cutscene = camera && camera->inCutsceneMode != 0;
    const char* rawCameraMode = camera ? camera->curcammode.ToChar() : nullptr;
    const char* cameraMode = rawCameraMode ? rawCameraMode : "-";

    char signature[256];
    std::snprintf(signature, sizeof(signature),
        "b=%d f=%d w=%d mob=%d inv=%d invopen=%d dlg=%d conv=%d "
        "menu=%d pause=%d dead=%d cam=%s dcam=%d cut=%d",
        bodyState, fullBodyState, weaponMode, mobInteract ? 1 : 0,
        inventory ? 1 : 0, inventoryOpen ? 1 : 0, dialog ? 1 : 0,
        conversationView ? 1 : 0, menu ? 1 : 0, paused ? 1 : 0,
        dead ? 1 : 0, cameraMode, dialogCam ? 1 : 0, cutscene ? 1 : 0);
    if (g_lastMonitorSignature == signature)
        return;
    g_lastMonitorSignature = signature;

    const Gothic_II_Addon::zSTRING stateName = npc->GetBodyStateName();
    const Gothic_II_Addon::zSTRING modifierNames =
        npc->GetBodyStateModifierNames();
    char line[512];
    std::snprintf(line, sizeof(line),
        "[%8.2fs] body=%s(%d) full=0x%X mods=%s | weapon=%d mob=%d "
        "inv=%d invopen=%d talk=%d conv=%d menu=%d pause=%d dead=%d | "
        "cam=%s dcam=%d cut=%d\n",
        (double)g_monitorElapsedSeconds, stateName.ToChar(), bodyState,
        (unsigned int)fullBodyState, modifierNames.ToChar(),
        weaponMode, mobInteract ? 1 : 0, inventory ? 1 : 0,
        inventoryOpen ? 1 : 0, dialog ? 1 : 0, conversationView ? 1 : 0,
        menu ? 1 : 0, paused ? 1 : 0, dead ? 1 : 0, cameraMode,
        dialogCam ? 1 : 0, cutscene ? 1 : 0);
    WriteMonitorLine(line);
}

// Reads the mouse of this frame and updates pitch, free look and lookback.
static void UpdateViewInput(
    Gothic_II_Addon::oCNpc* npc,
    float deltaTime)
{
    if (!npc)
        return;
    UpdateMovementState(npc, deltaTime);

    if (ViewIsPaused(npc)) {
        // A key pressed in a pause screen must not leak into the view when it
        // closes.
        g_lookKeyState = 0.0f;
        return;
    }
    if (!Gothic_II_Addon::zinput)
        return;

    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseWheel = 0.0f;
    Gothic_II_Addon::zinput->GetMousePos(mouseX, mouseY, mouseWheel);

    float next = g_pitchDegrees + mouseY * kMouseDegreesPerUnit;
    if (next < kPitchMinDegrees) next = kPitchMinDegrees;
    if (next > kPitchMaxDegrees) next = kPitchMaxDegrees;
    g_pitchDegrees = next;

    // Lookback: only while actually running and only from the engine's look
    // key. The weight blends so the view swings around instead of snapping.
    const bool lookTarget =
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

    // Free look is the default. The blacklist contains only the states where
    // the body itself must own the horizontal aim:
    //  - standard idle and locomotion, including a weapon in hand: the hero
    //    still turns to the mouse there, so the view must stay attached;
    //  - item pickup: the body bends and turns toward the item;
    //  - combat and hunt stances;
    //  - pause screens, handled above.
    // A dialogue and an open inventory keep the view free even though the body
    // is standing still there: the player must be able to look around.
    // Everything else - mobsi, item use, casting, sitting, the small transition
    // states - is free. This replaces the old whitelist, which kept missing
    // short interaction animations.
    const bool moving = PlayerIsMoving();
    const int weaponMode = npc->GetWeaponMode();
    // GetBodyState already masks down to the state number.
    const int bodyState = npc->GetBodyState();
    const bool inDialog = DialogIsActive(npc);
    const bool inInventory = InventoryIsOpen(npc);
    const bool pickup = bodyState == Gothic_II_Addon::BS_TAKEITEM;
    // The engine's pause is the same interface signal zMirrorWorld uses. For
    // the view it means the opposite: inventory and dialogue screens pause the
    // game, but the free look has to stay alive there.
    const bool interfacePause = Gothic_II_Addon::ogame &&
        Gothic_II_Addon::ogame->IsOnPause();
    const bool freeLookBlacklisted = !inDialog && !inInventory &&
        !interfacePause &&
        (BodyStateIsLocomotion(bodyState) ||
         BodyStateIsCombat(bodyState) ||
         pickup);
    // R at rest is the explicit exception to the idle part of the blacklist.
    // The same condition suppresses the body turn in PC_Turnings, so the view
    // turns without dragging the hero.
    const bool manualLook = LookKeyDown() && !moving &&
        weaponMode == Gothic_II_Addon::NPC_WEAPON_NONE &&
        !inDialog && !npc->IsDead();
    const bool freeLook = g_lookWeight <= 0.0f &&
        (manualLook || !freeLookBlacklisted);
    if (freeLook) {
        // Positive yaw in the camera code turns left, so the mouse has to be
        // subtracted: moving the mouse right turns the view right.
        float yaw = g_freeYawDegrees - mouseX * kMouseDegreesPerUnit;
        if (yaw < -kFreeYawMaxDegrees) yaw = -kFreeYawMaxDegrees;
        if (yaw > kFreeYawMaxDegrees) yaw = kFreeYawMaxDegrees;
        g_freeYawDegrees = yaw;
    }
    else if (g_freeYawDegrees != 0.0f && deltaTime > 0.0f) {
        // Moving or fighting again, or the lookback took over: pull the view
        // back in front of the body at a fixed speed, so it cannot wind up.
        const float step = kFreeYawReturnSpeed * deltaTime;
        if (g_freeYawDegrees > 0.0f)
            g_freeYawDegrees = g_freeYawDegrees > step
                ? g_freeYawDegrees - step : 0.0f;
        else
            g_freeYawDegrees = g_freeYawDegrees < -step
                ? g_freeYawDegrees + step : 0.0f;
    }

    // A weak time-based low-pass on the camera-only offset, matching the way
    // the body direction is smoothed. The input target stays immediate and
    // clamped; only the value applied to the camera is softened.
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

// Smoothstep of the pitch between the neck start and full angles.
static float ComputeNeckFactor() {
    const float range = kNeckForwardFullPitch - kNeckForwardStartPitch;
    float linear = (g_pitchDegrees - kNeckForwardStartPitch) / range;
    if (linear < 0.0f) linear = 0.0f;
    if (linear > 1.0f) linear = 1.0f;
    return linear * linear * (3.0f - 2.0f * linear);
}

// ---------------------------------------------------------------------------
// Field of view. The engine can overwrite it, so it is reapplied every frame
// while the head camera is active and the original value is restored after.
// ---------------------------------------------------------------------------
// Near clip plane. Restored when the head camera is released.
struct NearClipState {
    Gothic_II_Addon::zCCamera* camera = nullptr;
    float original = 0.0f;
};
static NearClipState g_nearClip;

// G2A API has no zCCamera::SetNearClipZ (G1 has one): write the field and
// rebuild the projection and frustum.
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
    // Restore only if the camera is still the active game camera; a stale
    // pointer after a level change must not be touched.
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

    const float width = camera->vpData.xdimFloat;
    const float height = camera->vpData.ydimFloat;
    const float aspect = (width > 0.0f && height > 0.0f) ? width / height : 4.0f / 3.0f;
    const float targetH = g_horizontalFovDegrees;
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
// Head visibility. The saved visual holds one extra reference owned by the
// plugin; SetNodeVisual takes its own reference for the restored visual.
// ---------------------------------------------------------------------------
struct HeadState {
    Gothic_II_Addon::zCModel* model = nullptr;
    Gothic_II_Addon::zCModelNodeInst* node = nullptr;
    Gothic_II_Addon::zCModelNodeInst* rootNode = nullptr;
    Gothic_II_Addon::zCModelNodeInst* helmetNode = nullptr;
    Gothic_II_Addon::zCModelNodeInst* jawsNode = nullptr;
    // Candidate yaw bones in mobsi poses, in the order of the menu option.
    Gothic_II_Addon::zCModelNodeInst* yawBones[kMobsiParentCount] = {};
    // The child bones' +Z can point forward or backward along the body; the
    // sign is measured once against the root and then kept.
    bool yawBoneFlip[kMobsiParentCount] = {};
    bool yawBoneFlipValid[kMobsiParentCount] = {};
    Gothic_II_Addon::zCVisual* savedVisual = nullptr;
};
static HeadState g_head;

// Makes a horizontal direction unit length. False when there is no usable
// direction (the bone points straight up or down).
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

// Horizontal forward of the root bone. BIP01's local +Z is rotated 90 degrees
// against the body facing; rotating it back gives the facing. The opposite
// sign looked backward in game.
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

// Attachments hidden by the plugin. Each holds one reference to its vob.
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
    for (int depth = 0; candidate && depth < 128; ++depth) {
        if (candidate == ancestor)
            return true;
        candidate = candidate->parentNode;
    }
    return false;
}

static bool IsHeadAttachmentNode(Gothic_II_Addon::zCModelNodeInst* node) {
    return node && (IsNodeAtOrBelow(node, g_head.node) ||
        node == g_head.helmetNode || node == g_head.jawsNode);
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

// Hides head attachments, including ones the engine attached after the last
// frame. Attachments that were detached or moved off the head are restored.
static void HideHeadAttachments(Gothic_II_Addon::zCModel* model) {
    for (size_t index = 0; index < g_hiddenAttachments.size();) {
        HiddenAttachment& hidden = g_hiddenAttachments[index];
        Gothic_II_Addon::zCModel::zTMdl_NodeVobAttachment* attachment =
            FindAttachment(model, hidden.vob);
        if (attachment && IsHeadAttachmentNode(attachment->mnode)) {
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
        if (!attachment.vob || !IsHeadAttachmentNode(attachment.mnode))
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

// Caches the bones the yaw can follow in mobsi poses (menu option
// XRotationMobParent). Mobsi poses turn the whole body, and the bone the
// engine rotates there is the one the view has to follow, so the bone is
// configurable.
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

    // The child bones' +Z runs along the body, but it can point forward or
    // backward in the rig. Decide the sign now, while the model is in its
    // normal pose; a sign that is known must never be re-decided from a mobsi
    // pose later.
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

// Hides or restores the BIP01 HEAD visual and its attachments, and refreshes
// the cached nodes when the model changes.
static void UpdateHeadVisibility(bool hide, Gothic_II_Addon::oCNpc* npc) {
    Gothic_II_Addon::zCModel* model = npc ? npc->GetModel() : nullptr;
    if (model && model == g_head.model && g_head.node) {
        bool found = false;
        for (int i = 0; i < model->nodeList.GetNum(); ++i)
            if (model->nodeList[i] == g_head.node) { found = true; break; }
        if (!found) ResetHeadState();
    }
    if (model != g_head.model) {
        // The model changed or disappeared: the saved visual belongs to the old
        // model, so only drop the plugin's reference.
        ResetHeadState();
        g_head.model = model;
        if (model) {
            Gothic_II_Addon::zSTRING headName("BIP01 HEAD");
            g_head.node = model->SearchNode(headName);
            // Optional exact alternate bone name for a transformed hero.
            // Never pick a jaw, neck or root heuristically on unknown rigs.
            if (!g_head.node && zoptions) {
                zSTRING other = zoptions->ReadString("zFirtsPerson", "FPAltHead", "HEAD");
                if (other.ToChar() && *other.ToChar()) g_head.node = model->SearchNode(other);
            }
            Gothic_II_Addon::zSTRING rootName("BIP01");
            g_head.rootNode = model->SearchNode(rootName);
            Gothic_II_Addon::zSTRING helmetName("ZS_HELMET");
            g_head.helmetNode = model->SearchNode(helmetName);
            Gothic_II_Addon::zSTRING jawsName("ZS_JAWS");
            g_head.jawsNode = model->SearchNode(jawsName);
            RefreshMobsiParentNodes(model, npc);
        }
    }
    if (!g_head.model || !g_head.node)
        return;

    if (hide) {
        // The engine re-attaches the head visual when the armor changes. Keep
        // the new visual as the restore target and hide it again.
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
    // During a dialogue the engine can point the camera target at the NPC.
    // The camera vob is still the player's, so the first-person view may stay
    // attached; otherwise the whole conversation would freeze the view.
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

// Body visibility. The engine's first-person handling hides the player's
// visual once the game runs unpaused, so the alpha alone is not enough and the
// values it wrote are captured once (when the plugin first binds) and restored
// when the binding is released. 0 = still unknown.
struct BodyAlphaState {
    Gothic_II_Addon::oCNpc* npc = nullptr;
    int savedShowVisual = 0;
    int savedAlphaEnabled = 0;
    float savedAlpha = 1.0f;
    int savedModelVisible = 0;
    int savedHandsOnly = 0;
};
static BodyAlphaState g_bodyAlpha;

// Makes the player's body renderable. Cheap, called every frame.
//
// Two groups of flags exist and the body needs both: the vob level ones
// (showVisual, visualAlpha) and the G2 model level ones - zCModel::isVisible
// and m_bDrawHandVisualsOnly ("draw the hands only" is what the native first
// person camera switches on). The model flags are the ones that actually
// decide it. G1 has no hands-only flag, which is why the body is never hidden
// there.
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
        // Restore only if it is still the same controlled player object.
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

// Render-time correction, G2A. Keep only the output of the input/yaw stage.
// Do not integrate a velocity, replay the mouse, or run DoAI a second time.
struct FpPose {
    oCNpc* owner = nullptr;
    zCVob* host = nullptr;
    zMAT4 basis;
    zVEC3 offset, sampledHead;
};
static FpPose g_fpPose;
static bool g_fpLate = true;
static float g_fpRadius = 19.0f;     // cm, zero disables both skin tests
static float g_fpLift = 7.0f;        // cm along neck -> head, not camera up
static bool g_fpHeadWeights = true;  // visors/horns outside the sphere

// Aggregated over half-second windows to avoid disk writes on every draw.
struct FpStats {
    int frames = 0, bound = 0, bsp = 0, skins = 0, rejected = 0, allSkins = 0;
    int faces = 0, cut = 0, byWeight = 0, ai = 0;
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

// World entry covers renderers that replace the BSP pass. At BSP entry the
// world may have advanced its vobs or activated a different view since DoAI.
// Re-read position, NOT the animated orientation. No accumulated correction.
static void FpResample(zCCamera& cam, oCNpc* npc, bool atBsp) {
    const zVEC3 head = npc->GetTrafoModelNodeToWorld(g_head.node).GetTranslation();
    const zVEC3 eye = head + g_fpPose.offset;
    if (!FpFinite(eye)) return;
    zCVob* vob = g_fpPose.host;
    const float gap = eye.Distance(vob->trafoObjToWorld.GetTranslation());
    // A world point at the eye must transform to (0,0,0) in view space.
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
        // The view may already be cached. Use the SDK setters, not a write
        // to camMatrix (which is the per-object world-view matrix).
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

// zCMeshSoftSkin::RenderSoftSkin is a real MSVC x86 __fastcall member:
// ECX=this, EDX=&context, then three stack arguments. No dummy EDX here!
using FpSkinFn = int(__fastcall*)(zCMeshSoftSkin*, zTRenderContext&,
    const zCArray<zMAT4*>&, zCRenderLightContainer*, float);
static CInvoke<FpSkinFn>* g_fpSkinHook = nullptr;
static_assert(sizeof(zCMeshSoftSkin::zTWeightEntry) == 17, "G2A packed weights");
static_assert(sizeof(zTPMTriangle) == 6 && sizeof(int) == 4, "G2A mesh layout");

// Points are relative to the sphere center in the SAME space as the palette.
// Test the whole triangle: long edges and the interior of a visor can cross
// the sphere even when all three vertices lie outside it.
static bool FpEdgeHit(const zVEC3& a, const zVEC3& b, float r2) {
    const zVEC3 ab = b - a;
    const float d = ab.Length_Sqr();
    const float t = -a.Dot(ab);
    return t > 0.0f && t < d && (a + ab * zVEC3(t / d)).Length_Sqr() <= r2;
}
static bool FpSphereHit(const zVEC3& a, const zVEC3& b, const zVEC3& c, float r) {
    for (int i = 0; i != 3; ++i) {
        if ((a[i] > r && b[i] > r && c[i] > r) ||
            (a[i] < -r && b[i] < -r && c[i] < -r)) return false;
    }
    const float r2 = r * r;
    if (a.Length_Sqr() <= r2 || b.Length_Sqr() <= r2 || c.Length_Sqr() <= r2 ||
        FpEdgeHit(a,b,r2) || FpEdgeHit(b,c,r2) || FpEdgeHit(c,a,r2)) return true;
    const zVEC3 n = (b-a).Cross(c-a);
    const float n2 = n.Length_Sqr(), plane = a.Dot(n);
    return n2 > 1e-10f && plane * plane <= r2 * n2 &&
        a.Cross(b).Dot(n) >= 0.0f && b.Cross(c).Dot(n) >= 0.0f &&
        c.Cross(a).Dot(n) >= 0.0f;
}

struct FpVertex { zVEC3 p; float head; };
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
static FpScratch g_fpScratch; // native G2A render thread; do not re-enter
static bool g_fpBusy = false;

static bool FpSkinPoints(zCMeshSoftSkin& skin, zCModel& model,
    const zCArray<zMAT4*>& bones, FpScratch& tmp)
{
    const int n = skin.posList.GetNum(), count = bones.GetNum();
    const int h = FpNodeIndex(&model, g_head.node);
    if (n <= 0 || n > 65536 || !skin.vertWeightStream || !bones.GetArray() ||
        h < 0 || h >= count || !bones[h]) return false;
    zVEC3 center = bones[h]->GetTranslation();
    const int parent = FpNodeIndex(&model, g_head.node->parentNode);
    if (parent >= 0 && parent < count && bones[parent]) {
        const zVEC3 axis = center - bones[parent]->GetTranslation();
        const float len = axis.Length();
        if (len > 0.01f) center += axis * zVEC3(g_fpLift / len);
    }
    if (!FpFinite(center)) return false;
    const int limit = count < 256 ? count : 256;
    bool headBone[256] = {};
    for (int i = 0; i < limit && i < model.nodeList.GetNum(); ++i)
        headBone[i] = IsHeadAttachmentNode(model.nodeList[i]);

    // Per position: int32 influence count, then packed {float w,x,y,z; u8 id}.
    // The SDK size query may walk the shared iterator. Preserve it before draw.
    unsigned char* saved = skin.iterator;
    int bytes = skin.GetVertWeightStreamSize();
    skin.iterator = saved;
    if (bytes < 4*n || bytes > 64*1024*1024) return false;
    const unsigned char* p = skin.vertWeightStream;
    tmp.vertices.resize(n);
    for (int v = 0; v < n; ++v) {
        if (bytes < 4) return false;
        int num;
        std::memcpy(&num, p, 4); p += 4; bytes -= 4;
        if (num < 1 || num > 256 || num > bytes / 17) return false;
        zVEC3 point(0.0f);
        float head = 0.0f, total = 0.0f;
        for (int j = 0; j < num; ++j, p += 17, bytes -= 17) {
            float f[4];
            std::memcpy(f, p, sizeof(f));
            const int id = p[16];
            if (id >= limit || id >= model.nodeList.GetNum() || !bones[id] ||
                !(f[0] >= 0.0f && f[0] <= 1.001f)) return false;
            const zVEC3 local(f[1], f[2], f[3]);
            point += ((*bones[id]) * local - center) * zVEC3(f[0]);
            if (headBone[id]) head += f[0];
            total += f[0];
        }
        if (!(total > 0.001f) || !FpFinite(point)) return false;
        tmp.vertices[v].p = point * zVEC3(1.0f / total);
        tmp.vertices[v].head = head / total;
    }
    return true;
}

// Keep LOD order, counts, vertex updates, wedge maps and materials untouched.
// Degenerate only the culled triangles in private index storage. Never write
// into the original data pool, even if multiple NPCs wear the same armor.
static bool FpBuildMask(zCMeshSoftSkin& skin, FpScratch& tmp) {
    tmp.swaps.clear();
    tmp.indices.clear();
    if (!skin.subMeshList || skin.numSubMeshes < 1 || skin.numSubMeshes > 1024)
        return false;
    int cut = 0, byWeight = 0;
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
            const bool rigidHead = g_fpHeadWeights && v[0]->head >= 0.5f &&
                v[1]->head >= 0.5f && v[2]->head >= 0.5f;
            if (rigidHead || FpSphereHit(v[0]->p, v[1]->p, v[2]->p, g_fpRadius)) {
                tri.wedge[2] = tri.wedge[1] = tri.wedge[0];
                ++cut;
                if (rigidHead) ++byWeight;
            }
        }
        if (cut != oldCut)
            tmp.swaps.push_back({ &sub.triList, sub.triList.GetArray(), nt, start });
    }
    if (g_monitorEnabled) {
        g_fpStats.cut += cut;
        g_fpStats.byWeight += byWeight;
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
    if (g_fpBusy || !skin || !player || ctx.vob != player || !ctx.cam ||
        !g_nativeFirstPersonActive || !FpBound(*ctx.cam, player) ||
        (ctx.world && ctx.world != player->GetHomeWorld()))
        return draw(skin, ctx, bones, lights, amount);
    if (g_monitorEnabled) ++g_fpStats.skins;
    FpBusyScope busy;
    FpScratch& tmp = g_fpScratch;
    bool ok = false;
    try {
        ok = FpSkinPoints(*skin, *g_head.model, bones, tmp) && FpBuildMask(*skin, tmp);
    } catch (...) { ok = false; } // allocation failure; nothing installed yet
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
    // G2A Names_G2A.hpp: zCBspTree::Render and zCMeshSoftSkin::RenderSoftSkin.
    if (g_fpLate) FpAttach(g_fpBspHook, 0x00530080u, &FpBspRender);
    if (g_fpRadius > 0) FpAttach(g_fpSkinHook, 0x005CEEA0u, &FpDrawSkin);
    char line[224];
    std::snprintf(line, sizeof(line),
        "[FP] late=%d bspHook=%d skinHook=%d radius=%.1f lift=%.1f weights=%d\n",
        int(g_fpLate), int(g_fpBspHook != nullptr), int(g_fpSkinHook != nullptr),
        g_fpRadius, g_fpLift, int(g_fpHeadWeights));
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
        "allSkins=%d skins=%d rejected=%d cut=%d/%d byWeight=%d\n",
        st.ms, st.ai, st.frames, st.bound, st.bsp, st.head, st.before,
        st.view, st.after, st.allSkins, st.skins, st.rejected, st.cut, st.faces, st.byWeight);
    WriteMonitorLine(line);
    st = FpStats(); st.started = now;
}

// Whatever the engine does to the visual during the frame, it is undone right
// before the world renders, and the values are put back right after the call,
// so the engine keeps seeing its own state and the savegames stay clean.
// zCWorld::Render is a plain non-virtual method, so its address is stable and
// it surrounds the world pass; the BSP hook checks the actual view later.
using WorldRenderFunction =
    void(__fastcall*)(Gothic_II_Addon::zCWorld*, void*, Gothic_II_Addon::zCCamera&);
static CInvoke<WorldRenderFunction>* g_worldRenderHook = nullptr;
static const uint32 kWorldRenderAddress = 0x00621700; // zCWorld::Render(zCCamera&)

static void __fastcall Hooked_zCWorld_Render(
    Gothic_II_Addon::zCWorld* self,
    void* ignoredEdx,
    Gothic_II_Addon::zCCamera& camera)
{
    // *hook invokes operator T() and returns the trampoline to the original.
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

// Low-pass state of the horizontal yaw direction.
static bool g_yawValid = false;
static float g_yawX = 0.0f;
static float g_yawZ = 0.0f;
static float g_yawInfluence = g_yawInfluenceMovement;

static float YawInfluenceTarget(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceMobsi;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE)
        return kYawInfluenceCombat;
    return g_yawInfluenceMovement;
}

// Blend time of the weight: the movement weight twists with the animation, so
// it gets a longer one. Mobsi and combat switch faster.
static float YawInfluenceTime(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceTime;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE)
        return kYawInfluenceTime;
    return kYawInfluenceMovementTime;
}

// Horizontal forward of a yaw bone. The bones below the root do not share the
// root's axis convention: their +Z runs along the body, so the root's quarter
// turn must not be applied - doing that leaves the camera permanently 90
// degrees off in mobsi poses. Such a bone can point forward or backward in the
// rig; the sign is measured once against the root's known facing and kept.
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

    // A vertical bone (spine, neck in the rest pose) has no usable sign at
    // load; take the first sample that is clearly not perpendicular and keep
    // it from then on.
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

// Frame time of the current frame, in seconds. 0 means "no valid sample".
static float FrameDeltaTime() {
    if (Gothic_II_Addon::ztimer == nullptr)
        return 0.0f;
    const float frameTime = Gothic_II_Addon::ztimer->frameTimeFloat;
    if (!std::isfinite(frameTime) || frameTime <= 0.0f)
        return 0.0f;
    const float seconds = frameTime * kMillisecondsToSeconds;
    return seconds < kMaximumFrameTime ? seconds : kMaximumFrameTime;
}

// Returns the camera base position: the head, lifted by the configured height
// offset. The head offset is used as is - damping it buys smoothness at the
// price of a lagging, heavy camera and never removed the jolts, which came
// from the engine's camera lead-in (see FinishCameraLeadIn).
static Gothic_II_Addon::zVEC3 ComputeCameraBasePosition(
    const Gothic_II_Addon::zVEC3& headPos)
{
    return headPos + Gothic_II_Addon::zVEC3(0.0f, g_cameraHeightOffset, 0.0f);
}

// ---------------------------------------------------------------------------
// Camera lead-in
// ---------------------------------------------------------------------------
// zCAICamera::AI_FirstPerson switches the camera to CAMMODFIRSTPERSON, whose
// scripted Caminst parameters move the camVob towards its target with
// veloTrans / veloRot (fields 74h / 78h) - a fraction of the remaining
// distance per frame, so the engine's own camera glides instead of snapping
// after a mode change.
//
// That glide is exactly what the plugin does not want: our camVob is driven by
// the head bone every frame, so a lead-in on top of it is pure lag (a slow
// start after mobsi, a dialog, a landing) and it replays every pop of the
// bone. The camera must jump straight to the head on the frame it is bound.
//
// The engine finishes the lead-in in a single update when the velocity is
// large enough and stops applying it afterwards. That is the difference
// between 87bc573 (the velocity was set once, before the binding, and left in
// place - so the engine kept stepping) and d5fce22 (nothing to step with).
// Rising it every frame while bound lets the lead-in retire itself, and it is
// not raised while unbound, so the engine never keeps a stale velocity.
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

    // Already bound to the head, so the engine has nothing left to lead the
    // camera to. Done before the camera is read, so this frame is not dragged.
    FinishCameraLeadIn(camera);

    // Frame time of this frame (0 = no valid sample).
    const float deltaTime = FrameDeltaTime();

    // Mouse look of this frame: pitch, free look and lookback. The movement
    // state that picks between them is sampled here as well.
    UpdateViewInput(npc, deltaTime);

    Gothic_II_Addon::zVEC3 forward;
    Gothic_II_Addon::zCVob* camVob = camera->camVob;
    // Copy: keeps every matrix element the engine set, only the basis and
    // position below are replaced.
    Gothic_II_Addon::zMAT4 cameraWorld = camVob->trafoObjToWorld;

    // Head node world position (used for the position offset).
    const Gothic_II_Addon::zMAT4 headWorld =
        npc->GetTrafoModelNodeToWorld(g_head.node);
    const Gothic_II_Addon::zVEC3 headPos = headWorld.GetTranslation();

    // Yaw: horizontal direction of the configured model bone. Falls back to
    // the body facing when the bone is missing or points straight up/down.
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
        // Bone pointing straight up or down: fall back to the body facing.
        forward = npc->GetAtVectorWorld();
        forward[VY] = 0.0f;
        forwardLen = std::sqrt(
            forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
        if (forwardLen < 1e-6f)
            return;
    }
    forward[VX] /= forwardLen;
    forward[VZ] /= forwardLen;

    // Blend the bone direction toward body facing by the state weight.
    const float yawTarget = YawInfluenceTarget(npc);
    if (!g_yawValid || deltaTime <= 0.0f) {
        g_yawInfluence = yawTarget;
    }
    else {
        // Frame-rate independent: same blend for 30 and 120 fps.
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

    // Low-pass filter on the horizontal direction to damp animation jitter.
    // Time-based, so the lag does not change with the frame rate.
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

    // Camera-only yaw: free look and lookback. Applied after the body-relative
    // filter, so the mouse turns the view without dragging the hero or the
    // filter behind it. A positive angle turns left, which is why the mouse
    // delta is subtracted where the free look is accumulated.
    const float viewYawDegrees =
        g_freeYawSmoothed + kLookBackYawDegrees * g_lookWeight;
    if (viewYawDegrees != 0.0f) {
        const float turn = viewYawDegrees * kPiValue / 180.0f;
        const float turnCs = std::cos(turn);
        const float turnSn = std::sin(turn);
        forward = Gothic_II_Addon::zVEC3(
            forward[VX] * turnCs - forward[VZ] * turnSn,
            0.0f,
            forward[VX] * turnSn + forward[VZ] * turnCs);
    }

    // Right: always right = up x forward (right-handed basis). The sign must
    // never be taken from the engine's right vector: during mobsi (bench, bed)
    // the engine camera yaw differs by more than 90 degrees, the dot product
    // flips and the basis becomes left-handed - the whole world renders inside
    // out (inverted normals, location culling everything as back-facing).
    Gothic_II_Addon::zVEC3 right(forward[VZ], 0.0f, -forward[VX]);

    // Pitch: rotate forward/up around the right axis. Positive pitch looks down.
    const float radians = g_pitchDegrees * kPiValue / 180.0f;
    const float cs = std::cos(radians);
    const float sn = std::sin(radians);
    Gothic_II_Addon::zVEC3 at(
        forward[VX] * cs,
        -sn,
        forward[VZ] * cs);
    Gothic_II_Addon::zVEC3 up(
        forward[VX] * sn,
        cs,
        forward[VZ] * sn);

    // Position: the head plus a forward push that grows when looking down.
    // Lookback pushes the eye further along the view. At 180 degrees the view
    // points behind the hero, so this is the backward offset that keeps the
    // near plane out of the neck.
    const float forwardDistance =
        g_cameraForwardOffset + g_neckForwardMaximum * ComputeNeckFactor() +
        kLookBackBackwardOffset * g_lookWeight;
    const Gothic_II_Addon::zVEC3 basePos = ComputeCameraBasePosition(headPos);
    const Gothic_II_Addon::zVEC3 eyePos =
        basePos + forward * Gothic_II_Addon::zVEC3(forwardDistance);

    if (!FpFinite(eyePos) || !FpFinite(at) || !FpFinite(up)) return;
    cameraWorld.SetRightVector(right);
    cameraWorld.SetUpVector(up);
    cameraWorld.SetAtVector(at);
    cameraWorld.SetTranslation(eyePos);
    g_fpPose.owner = npc;
    g_fpPose.host = camVob;
    g_fpPose.basis = cameraWorld;
    g_fpPose.sampledHead = headPos;
    g_fpPose.offset = zVEC3(0.0f, g_cameraHeightOffset, 0.0f) +
        forward * zVEC3(forwardDistance);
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

// ---------------------------------------------------------------------------
// zCWorld::Render hook (body visibility, see Hooked_zCWorld_Render)
// ---------------------------------------------------------------------------
static bool g_renderHookTried = false;

static void InstallRenderHook() {
    // zCWorld::Render is not virtual: install once, as early as possible.
    if (g_worldRenderHook || g_renderHookTried)
        return;
    g_renderHookTried = true;
    FpInstall();

    // A bare address is a valid TInstance (it holds a void32).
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

    // SetMode selects the final preset directly; no AI_FirstPerson/AI_Normal
    // transition is involved.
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

// Slider options. The engine stores a slider position as index / count (0..1)
// and the plugin maps the index to minimum + index * step.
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

// Choice options. The engine stores a choicebox as the index of the selected
// entry; the plugin maps the index to a value.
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
    // Show the newly selected bone immediately instead of gliding from the
    // previous one.
    g_yawValid = false;
    return 0;
}

// On a new game / a load the state of the previous world is invalid: the yaw
// filter must snap instead of gliding from the old direction.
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

    // Physical centimeters, NOT the normalized menu slider format.
    g_fpLate = options->ReadInt("zFirtsPerson", "FPLateCamera", 1) != 0;
    g_fpHeadWeights = options->ReadInt("zFirtsPerson", "FPHeadWeights", 1) != 0;
    const int radiusCm = options->ReadInt("zFirtsPerson", "FPHeadRadius", 19);
    const int liftCm = options->ReadInt("zFirtsPerson", "FPHeadLift", 7);
    g_fpRadius = float(radiusCm < 0 ? 0 : (radiusCm > 80 ? 80 : radiusCm));
    g_fpLift = float(liftCm < -40 ? -40 : (liftCm > 40 ? 40 : liftCm));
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

    // State monitor: sampled from the app loop, so states that suspend the
    // camera AI (dialogue, inventory, pause) are captured too. The clock keeps
    // running and Home may toggle the monitor at any time. The world guard
    // keeps the sampler away from the main menu, where there is no player.
    g_monitorElapsedSeconds += FrameDeltaTime();
    UpdateMonitorToggle();
    FpReport();
    if (Gothic_II_Addon::ogame && Gothic_II_Addon::ogame->GetGameWorld())
        MonitorLogFrame(Gothic_II_Addon::player);

    // The mode follows the menu option; it is applied as soon as the camera exists.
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
