// zFirstPerson — direct first-person mode toggle for Gothic II Addon.
//
// Camera: after the native zCAICamera::DoAI runs, the camera vob is placed at
// the player position plus a smoothed BIP01 HEAD offset, lifted and pushed
// forward (plus a neck-compensation term while
// looking down). Yaw follows the BIP01 root bone (low-pass filtered); pitch is driven
// by the mouse and clamped. The player's body is kept opaque while the head
// camera is active.
// Head: hidden only while this binding is active, re-hidden every frame (the
// engine re-attaches the head visual on armor changes), restored otherwise.
// Head attachments (helmet, jaws, anything under the head) are hidden the same
// way.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
// Pitch (mouse-driven)
// ---------------------------------------------------------------------------
static const float kMouseDegreesPerUnit = 0.2f;
static const float kPitchMinDegrees = -85.0f;
static const float kPitchMaxDegrees = 85.0f;
static float g_pitchDegrees = 0.0f;

// Menu options (section zFirtsPerson of Gothic.ini), see Plugin.d.
// The plugin is enabled right after start; the option switches the mode.
static bool g_pluginEnabled = true;

// Camera offsets. The height is applied on top of
// the smoothed head offset; the forward offset is along the horizontal view.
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

// Position smoothing: the head offset relative to the player is low-passed, so
// the camera does not follow every animation jitter of the head.
static const float kPositionSmoothingTime = 0.090f;   // seconds
static const float kHeadPositionInfluence = 0.18f;
static const float kMaximumPositionLag = 2.0f;
static const float kTeleportSnapDistance = 50.0f;
static const float kMillisecondsToSeconds = 0.001f;

// Per-frame blend factor for the horizontal yaw direction (lag about 3x
// shorter than with 0.15).
static const float kYawSmoothing = 0.45f;

// How much of the BIP01 root bone yaw is used, by player state (1 = full bone,
// 0 = body facing only). Changes are blended over time, not switched.
static const float kYawInfluenceMobsi = 1.0f;
static const float kYawInfluenceMovement = 0.2f;
static const float kYawInfluenceCombat = 0.0f;
static const float kYawInfluenceSmoothing = 0.05f; // per-frame blend of the weight

// Horizontal FOV in first-person is set from the menu (default 120). Vertical
// FOV follows from the viewport aspect.
static const float kFovToleranceDegrees = 0.01f;
static const float kPiValue = 3.14159265358979f;

static void UpdatePitchInput() {
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseWheel = 0.0f;
    Gothic_II_Addon::zinput->GetMousePos(mouseX, mouseY, mouseWheel);

    float next = g_pitchDegrees + mouseY * kMouseDegreesPerUnit;
    if (next < kPitchMinDegrees) next = kPitchMinDegrees;
    if (next > kPitchMaxDegrees) next = kPitchMaxDegrees;
    g_pitchDegrees = next;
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
    Gothic_II_Addon::zCVisual* savedVisual = nullptr;
};
static HeadState g_head;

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

// Hides or restores the BIP01 HEAD visual and its attachments, and refreshes
// the cached nodes when the model changes.
static void UpdateHeadVisibility(bool hide, Gothic_II_Addon::oCNpc* npc) {
    Gothic_II_Addon::zCModel* model = npc ? npc->GetModel() : nullptr;
    if (model != g_head.model) {
        // The model changed or disappeared: the saved visual belongs to the old
        // model, so only drop the plugin's reference.
        ResetHeadState();
        g_head.model = model;
        if (model) {
            Gothic_II_Addon::zSTRING headName("BIP01 HEAD");
            g_head.node = model->SearchNode(headName);
            Gothic_II_Addon::zSTRING rootName("BIP01");
            g_head.rootNode = model->SearchNode(rootName);
            Gothic_II_Addon::zSTRING helmetName("ZS_HELMET");
            g_head.helmetNode = model->SearchNode(helmetName);
            Gothic_II_Addon::zSTRING jawsName("ZS_JAWS");
            g_head.jawsNode = model->SearchNode(jawsName);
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
    if (camera->target != Gothic_II_Addon::player)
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
    Gothic_II_Addon::oCNpc* npc = nullptr;
    bool alphaEnabled = false;
    float alpha = 1.0f;
};
static BodyAlphaState g_bodyAlpha;

static void UpdateBodyAlpha(bool bind, Gothic_II_Addon::oCNpc* npc) {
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
// TEMP DEBUG (remove after the jerk investigation): log camera jumps.
static bool g_dbgFallback = false;
static bool g_dbgPrevValid = false;
static Gothic_II_Addon::zVEC3 g_dbgPrevEye;
static void DebugLogCameraJump(
    const Gothic_II_Addon::zVEC3& eye,
    const Gothic_II_Addon::zVEC3& playerPos,
    const Gothic_II_Addon::zVEC3& headPos)
{
    if (g_dbgPrevValid) {
        const float jump = eye.Distance(g_dbgPrevEye);
        if (jump > 0.05f) {
            if (FILE* f = std::fopen("GothUnion_camdebug.txt", "a")) {
                std::fprintf(f,
                    "jump=%.3f eyeY=%.3f playerY=%.3f headY=%.3f headOffY=%.3f fallback=%d pitch=%.1f\n",
                    jump, eye[VY], playerPos[VY], headPos[VY],
                    headPos[VY] - playerPos[VY], g_dbgFallback ? 1 : 0,
                    g_pitchDegrees);
                std::fclose(f);
            }
        }
    }
    g_dbgPrevEye = eye;
    g_dbgPrevValid = true;
}

static bool g_yawValid = false;
static float g_yawX = 0.0f;
static float g_yawZ = 0.0f;
static float g_yawInfluence = kYawInfluenceMovement;

static float YawInfluenceTarget(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceMobsi;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE)
        return kYawInfluenceCombat;
    return kYawInfluenceMovement;
}

// Low-pass state of the head offset relative to the player position.
struct PositionState {
    bool valid = false;
    Gothic_II_Addon::zVEC3 smoothedHeadOffset;
    Gothic_II_Addon::zVEC3 previousPlayerPosition;
    Gothic_II_Addon::zVEC3 previousHeadPosition;
};
static PositionState g_position;

// Returns the camera base position: the player position, the smoothed head
// offset and the height offset. Snaps on the first frame, after a teleport
// and when no valid frame time is available.
static Gothic_II_Addon::zVEC3 ComputeCameraBasePosition(
    Gothic_II_Addon::oCNpc* npc,
    const Gothic_II_Addon::zVEC3& headPos)
{
    const Gothic_II_Addon::zVEC3 playerPos = npc->GetPositionWorld();
    const Gothic_II_Addon::zVEC3 headOffset = headPos - playerPos;

    const bool timerValid =
        Gothic_II_Addon::ztimer != nullptr &&
        std::isfinite(Gothic_II_Addon::ztimer->frameTimeFloat) &&
        Gothic_II_Addon::ztimer->frameTimeFloat >= 0.0f;
    const float deltaTime = timerValid
        ? Gothic_II_Addon::ztimer->frameTimeFloat * kMillisecondsToSeconds
        : 0.0f;

    bool snap = !g_position.valid || !timerValid;
    if (!snap) {
        const float playerTravel =
            playerPos.Distance(g_position.previousPlayerPosition);
        const float headTravel =
            headPos.Distance(g_position.previousHeadPosition);
        snap = playerTravel > kTeleportSnapDistance ||
            headTravel > kTeleportSnapDistance;
    }

    if (snap) {
        g_position.smoothedHeadOffset = headOffset;
    }
    else {
        const Gothic_II_Addon::zVEC3 stable = g_position.smoothedHeadOffset;
        // Only part of the animated displacement away from the stable offset
        // reaches the filter.
        const Gothic_II_Addon::zVEC3 target =
            stable + (headOffset - stable) *
                Gothic_II_Addon::zVEC3(kHeadPositionInfluence);
        const float alpha =
            1.0f - std::exp(-deltaTime / kPositionSmoothingTime);
        Gothic_II_Addon::zVEC3 smoothed =
            stable + (target - stable) * Gothic_II_Addon::zVEC3(alpha);

        const Gothic_II_Addon::zVEC3 lagVector = smoothed - headOffset;
        const float lag = lagVector.Length();
        if (lag > kMaximumPositionLag && lag > 0.0f)
            smoothed = headOffset +
                lagVector * Gothic_II_Addon::zVEC3(kMaximumPositionLag / lag);
        g_position.smoothedHeadOffset = smoothed;
    }

    g_position.valid = true;
    g_position.previousPlayerPosition = playerPos;
    g_position.previousHeadPosition = headPos;

    return playerPos + g_position.smoothedHeadOffset +
        Gothic_II_Addon::zVEC3(0.0f, g_cameraHeightOffset, 0.0f);
}

static void ApplyHeadCamera(
    Gothic_II_Addon::zCAICamera* camera,
    Gothic_II_Addon::zCVob* hostVob)
{
    Gothic_II_Addon::oCNpc* npc = Gothic_II_Addon::player;
    const bool bind = CanBindHeadCamera(camera, hostVob);

    UpdateHeadVisibility(bind, npc);
    UpdateBodyAlpha(bind, npc);
    UpdateFov(bind);
    UpdateNearClip(bind);
    if (!bind || !g_head.node) {
        g_yawValid = false;
        g_position.valid = false;
        return;
    }

    UpdatePitchInput();

    Gothic_II_Addon::zVEC3 forward;
    Gothic_II_Addon::zCVob* camVob = camera->camVob;
    // Copy: keeps every matrix element the engine set, only the basis and
    // position below are replaced.
    Gothic_II_Addon::zMAT4 cameraWorld = camVob->trafoObjToWorld;

    // Head node world position (used for the position offset).
    const Gothic_II_Addon::zMAT4 headWorld =
        npc->GetTrafoModelNodeToWorld(g_head.node);
    const Gothic_II_Addon::zVEC3 headPos = headWorld.GetTranslation();

    // Yaw: horizontal direction of the BIP01 root bone (not NECK, not PELVIS:
    // the pelvis tilts in combat poses). Falls back to the body facing when
    // the bone is missing.
    if (g_head.rootNode) {
        // The root bone's facing is rotated 90 degrees relative to the body.
        // Rotate it back (checked in game: the opposite sign looked backward).
        const Gothic_II_Addon::zVEC3 rootAt =
            npc->GetTrafoModelNodeToWorld(g_head.rootNode).GetAtVector();
        forward = Gothic_II_Addon::zVEC3(rootAt[VZ], 0.0f, -rootAt[VX]);
    }
    else {
        forward = npc->GetAtVectorWorld();
    }
    forward[VY] = 0.0f;
    float forwardLen = std::sqrt(
        forward[VX] * forward[VX] + forward[VZ] * forward[VZ]);
    g_dbgFallback = forwardLen < 0.2f;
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

    // Blend the bone direction toward body facing by the state weight.
    const float yawTarget = YawInfluenceTarget(npc);
    if (!g_yawValid)
        g_yawInfluence = yawTarget;
    else
        g_yawInfluence += (yawTarget - g_yawInfluence) * kYawInfluenceSmoothing;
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
    forward = Gothic_II_Addon::zVEC3(
        g_yawX / smoothedLen, 0.0f, g_yawZ / smoothedLen);

    // Right: horizontal and perpendicular to forward. The sign is fixed by
    // the basis handedness (det +1). Flipping it to match the engine's
    // previous right vector mirrors the matrix when the bone facing differs
    // by ~180 degrees (e.g. mob interactions), which inverts normals.
    Gothic_II_Addon::zVEC3 right(forward[VZ], 0.0f, -forward[VX]);

    // Pitch: rotate forward/up around the right axis. Positive pitch looks down.
    const float radians = g_pitchDegrees * 3.14159265358979f / 180.0f;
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

    // Position: smoothed base plus a forward push that grows when looking down.
    const float forwardDistance =
        g_cameraForwardOffset + g_neckForwardMaximum * ComputeNeckFactor();
    const Gothic_II_Addon::zVEC3 basePos = ComputeCameraBasePosition(npc, headPos);
    const Gothic_II_Addon::zVEC3 eyePos =
        basePos + forward * Gothic_II_Addon::zVEC3(forwardDistance);

    cameraWorld.SetRightVector(right);
    cameraWorld.SetUpVector(up);
    cameraWorld.SetAtVector(at);
    cameraWorld.SetTranslation(eyePos);
    DebugLogCameraJump(eyePos, npc->GetPositionWorld(), headPos);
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
    g_nativeFirstPersonActive = enabled;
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

void Game_Entry() {}
void Game_Init() {
    g_nativeFirstPersonActive = false;

    Gothic_II_Addon::zCOption* options = Gothic_II_Addon::zoptions;
    if (!options)
        return;

    options->InsertChangeHandler("zFirtsPerson", "Enabled", Change_Enabled);
    options->InsertChangeHandler("zFirtsPerson", "kCameraHeightOffset", Change_CameraHeightOffset);
    options->InsertChangeHandler("zFirtsPerson", "kNeckForwardMaximum", Change_NeckForwardMaximum);
    options->InsertChangeHandler("zFirtsPerson", "kCameraForwardOffset", Change_CameraForwardOffset);
    options->InsertChangeHandler("zFirtsPerson", "kHorizontalFovDegrees", Change_HorizontalFovDegrees);
    options->InsertChangeHandler("zFirtsPerson", "kNearClipZ", Change_NearClipZ);

    g_pluginEnabled = options->ReadInt("zFirtsPerson", "Enabled", 1) != 0;
    g_cameraHeightOffset = LoadSlider("kCameraHeightOffset", kHeightSpec);
    g_neckForwardMaximum = LoadSlider("kNeckForwardMaximum", kNeckSpec);
    g_cameraForwardOffset = LoadSlider("kCameraForwardOffset", kForwardSpec);
    g_horizontalFovDegrees = LoadSlider("kHorizontalFovDegrees", kFovSpec);

    g_nearClipEnabled = options->EntryExists("zFirtsPerson", "kNearClipZ") != 0;
    if (g_nearClipEnabled)
        g_nearClipZ = LoadSlider("kNearClipZ", kNearSpec);
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false);
    ResetHeadState();
}
void Game_PreLoop() {}
void Game_Loop() {
    InstallDoAIHook();

    // The mode follows the menu option; it is applied as soon as the camera exists.
    if (g_pluginEnabled != g_nativeFirstPersonActive)
        SetNativeFirstPerson(g_pluginEnabled);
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
