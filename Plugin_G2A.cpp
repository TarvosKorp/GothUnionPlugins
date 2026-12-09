// zFirstPerson — direct first-person mode toggle for Gothic II Addon.
//
// Camera: after the native zCAICamera::DoAI runs, the camera vob is placed at
// the BIP01 HEAD, lifted and pushed forward (plus a neck-compensation term
// while looking down). Yaw follows a model bone chosen by the player state
// (low-pass filtered); pitch is driven by the mouse and clamped. The player's
// body is kept opaque while the head camera is active.
// Head: hidden only while this binding is active, re-hidden every frame (the
// engine re-attaches the head visual on armor changes), restored otherwise.
// Head attachments (helmet, jaws, anything under the head) are hidden the same
// way, and helmets that are a part of the body mesh are cut out of its index
// buffer (see the head mask section).
// View: the view can be turned away from the body while standing (option
// XFreeRotation) and around by the look key - the camera only, the body is
// turned by whatever does not fit into the limit.
#include <cmath>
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

// Raw mouse deltas of this frame, see UpdatePitchInput.
static float g_mouseYaw = 0.0f;
static float g_mousePitch = 0.0f;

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

// Frame time is clamped by the same bound the engine uses for its own
// interpolation, so a hitch or a debug pause cannot bend the damping curve.
static const float kMaximumFrameTime = 0.05f;         // seconds

// Damping time of the horizontal yaw direction, in seconds. Kept short: the
// view must respond immediately, the jolts are fixed at the source and not by
// filtering the angle. At 60 fps this equals the former per-frame factor 0.45.
static const float kYawTime = 0.030f;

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

// Maximal turn of the view away from the body, in degrees (menu option
// XFreeRotation). The yaw always turns back towards the body once the player
// moves, so the angle cannot wind up.
static const int kFreeRotationSteps = 19; // 0..180, step 10
static float g_freeRotationDegrees = 0.0f; // 0 = the engine decides

// The speed the yaw unwinds at after the player has moved, in degrees per
// second.
static const float kFreeRotationReturnSpeed = 240.0f;

// Look back (the engine's look key while running): the view turns around by
// this many degrees, and the pitch of the look key is added on top.
static const float kLookBackYawDegrees = 180.0f;
static const int kLookBackPitchSpeed = 40;   // degrees per second, look key
static const float kLookStateTime = 0.25f;   // blend in/out, seconds

// The view angle around the body is kept slightly inside the limit so that
// the camera never lands exactly on the body axis.
static const float kFreeRotationMargin = 0.02f;

// Horizontal FOV in first-person is set from the menu (default 120). Vertical
// FOV follows from the viewport aspect.
static const float kFovToleranceDegrees = 0.01f;
static const float kPiValue = 3.14159265358979f;

// Logical keys (zInput_Const.h). The look keys are the engine's own turn keys:
// they are what the addon binds the view to, so the plugin reads the same keys
// the player has bound and never needs a binding of its own.
static const int kLogicalLookUp = GAME_UP;
static const int kLogicalLookDown = GAME_DOWN;
static const int kLogicalLookLeft = GAME_LEFT;
static const int kLogicalLookRight = GAME_RIGHT;

static bool LookKeyDown(int logicalKey) {
    if (!Gothic_II_Addon::zinput)
        return false;
    return Gothic_II_Addon::zinput->GetState((unsigned short)logicalKey) > 0.5f;
}

// A pressed key stays "held" for a moment: the engine releases the key during
// single frames of a key repeat, and a key that has just been pressed uses the
// same state, so the look key cannot switch the view state twice.
static float g_lookHeldTimer = 0.0f;
static const float kLookHoldTime = 0.10f;

static void UpdateLookKey(float deltaTime) {
    if (LookKeyDown(kLogicalLookUp) || LookKeyDown(kLogicalLookDown) ||
        LookKeyDown(kLogicalLookLeft) || LookKeyDown(kLogicalLookRight))
        g_lookHeldTimer = kLookHoldTime;
    else if (g_lookHeldTimer > 0.0f)
        g_lookHeldTimer -= deltaTime;
}

static bool LookKeyHeld() {
    return g_lookHeldTimer > 0.0f;
}

// The look keys, as a turning speed of the view. Turned into an angle below.
static float g_lookPitchDirection = 0.0f;

// Reads the mouse of this frame and applies the pitch.
//
// The vertical axis needs no balance with the horizontal one as long as the
// camera is bolted to the body: the engine turns the hero by the whole
// horizontal mouse, and the pitch is the only vertical motion. Only when the
// view is cut loose from the body does the engine still turn the hero, so the
// additive pitch would make the axis twice as fast - there the horizontal
// turn is derived from the vertical one instead, see UpdateHorizontalTurn.
static void UpdatePitchInput() {
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float mouseWheel = 0.0f;
    Gothic_II_Addon::zinput->GetMousePos(mouseX, mouseY, mouseWheel);

    g_mouseYaw = mouseX;
    g_mousePitch = mouseY;

    float next = g_pitchDegrees + mouseY * kMouseDegreesPerUnit;
    if (next < kPitchMinDegrees) next = kPitchMinDegrees;
    if (next > kPitchMaxDegrees) next = kPitchMaxDegrees;
    g_pitchDegrees = next;

    g_lookPitchDirection = 0.0f;
    if (LookKeyDown(kLogicalLookUp))
        g_lookPitchDirection -= 1.0f;
    if (LookKeyDown(kLogicalLookDown))
        g_lookPitchDirection += 1.0f;
    // Left and right are read by the look state, not by the pitch.
    (void)kLogicalLookLeft;
    (void)kLogicalLookRight;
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

static void ResetHeadMeshState();
static void UpdateHeadMesh(bool hide, Gothic_II_Addon::zCModel* model);

static void ResetHeadState() {
    RestoreFov();
    RestoreNearClip();
    RestoreHiddenAttachments();
    ResetHeadMeshState();
    ReleaseSavedHeadVisual();
    g_head = HeadState();
}

// Cached bone of the mobsi parent option (XRotationMobParent). Mobsi poses
// turn the whole body, and the bone the engine rotates there is the one the
// view has to follow, so the bone is configurable.
static Gothic_II_Addon::zCModelNodeInst* g_mobsiParentNode = nullptr;

// Repairs the cached mobsi parent bone after a model change or an option
// change.
static void RefreshMobsiParentNode(Gothic_II_Addon::zCModel* model) {
    g_mobsiParentNode = nullptr;
    if (!model)
        return;
    Gothic_II_Addon::zSTRING name(kMobsiParentNames[g_mobsiParent]);
    g_mobsiParentNode = model->SearchNode(name);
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
            RefreshMobsiParentNode(model);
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
        UpdateHeadMesh(true, g_head.model);
    }
    else {
        if (g_head.savedVisual) {
            if (g_head.node->nodeVisual == nullptr)
                g_head.model->SetNodeVisual(g_head.node, g_head.savedVisual, 0);
            ReleaseSavedHeadVisual();
        }
        RestoreHiddenAttachments();
        UpdateHeadMesh(false, g_head.model);
    }
}

// ---------------------------------------------------------------------------
// Head masks that are part of the body mesh
// ---------------------------------------------------------------------------
// A helmet is not always a separate node visual: it is often a piece of the
// body soft-skin mesh, weighted to the head bone. Hiding the head node does
// not touch it, and it is worse than a visible helmet - it is skinned to the
// head, which lags behind the camera.
//
// The mesh is drawn by the model, not by the node, so there is no switch to
// flip. What can be changed safely is the index buffer: every submesh keeps
// its triangles in one array, and they are drawn as a smooth winding with a
// running counter. Repacking the array so that the triangles of the head move
// to its end and lowering the counter leaves them out of the draw, while the
// rest of the mesh keeps its order. A copy of the original array is kept next
// to it to put everything back.

struct MeshHeadMask {
    Gothic_II_Addon::zCProgMeshProto::zCSubMesh* subMesh = nullptr;
    // Copy of the original triangles, owned by the plugin.
    std::vector<Gothic_II_Addon::zCProgMeshProto::zTPMTriangle> original;
};

static std::vector<MeshHeadMask> g_meshHeadMask;

static void RestoreMeshIndices() {
    for (const MeshHeadMask& mask : g_meshHeadMask) {
        Gothic_II_Addon::zCProgMeshProto::zCSubMesh* subMesh = mask.subMesh;
        if (!subMesh || mask.original.empty())
            continue;
        // A rebuilt submesh has a different buffer; writing the old triangles
        // into it would corrupt a mesh that no longer matches them.
        if (subMesh->triList.GetNum() != (int)mask.original.size())
            continue;
        Gothic_II_Addon::zCProgMeshProto::zTPMTriangle* triangles =
            subMesh->triList.GetArray();
        if (!triangles)
            continue;
        std::memcpy(triangles, &mask.original[0],
            mask.original.size() *
                sizeof(Gothic_II_Addon::zCProgMeshProto::zTPMTriangle));
    }
    g_meshHeadMask.clear();
}

struct HeadVertexMask {
    Gothic_II_Addon::zCMeshSoftSkin* mesh = nullptr;
    std::vector<unsigned char> isHead; // per vertex, 1 = weighted to the head
};

// Marks the vertices that are skinned to the head, reading the packed weight
// stream of the mesh: one byte of count, then that many (one byte node index,
// one byte weight from 0 to 255) pairs. The layout is checked for every
// vertex; anything unexpected drops the whole mask, because a wrong mask
// would punch holes into the body.
static bool BuildHeadVertexMask(
    Gothic_II_Addon::zCMeshSoftSkin* mesh,
    int headNodeIndex,
    HeadVertexMask& mask)
{
    const int numVerts = mesh->posList.GetNum();
    const unsigned char* stream = mesh->vertWeightStream;
    if (numVerts <= 0 || !stream)
        return false;

    mask.isHead.assign((size_t)numVerts, 0);
    for (int vert = 0; vert < numVerts; ++vert) {
        const int numWeights = *stream++;
        if (numWeights <= 0 || numWeights > 8)
            return false;
        for (int weight = 0; weight < numWeights; ++weight) {
            const int nodeIndex = *stream++;
            const int nodeWeight = *stream++;
            // Half and more of the vertex belongs to the head.
            if (nodeIndex == headNodeIndex && nodeWeight * 2 >= 255)
                mask.isHead[vert] = 1;
        }
    }
    mask.mesh = mesh;
    return true;
}

// Index of the head bone among the nodes this mesh is skinned to.
static int SkinNodeIndex(
    Gothic_II_Addon::zCModel* model,
    Gothic_II_Addon::zCMeshSoftSkin* mesh,
    Gothic_II_Addon::zCModelNodeInst* node)
{
    if (!node)
        return -1;
    const int numNodes = model->nodeList.GetNumInList();
    for (int index = 0; index < numNodes; ++index) {
        if (model->nodeList[index] != node)
            continue;
        const int numSkinNodes = mesh->nodeIndexList.GetNumInList();
        for (int skin = 0; skin < numSkinNodes; ++skin) {
            if ((int)mesh->nodeIndexList[skin] == index)
                return skin;
        }
        return -1;
    }
    return -1;
}

static bool IsHeadVertex(const HeadVertexMask& mask, unsigned short vertex) {
    if ((int)mask.isHead.size() <= (int)vertex)
        return false;
    return mask.isHead[vertex] != 0;
}

// Masks of every mesh that carries vertices weighted to the head.
static void BuildHeadVertexMasks(
    Gothic_II_Addon::zCModel* model,
    std::vector<HeadVertexMask>& masks)
{
    masks.clear();
    const int numMeshes = model->meshSoftSkinList.GetNumInList();
    for (int index = 0; index < numMeshes; ++index) {
        Gothic_II_Addon::zCMeshSoftSkin* mesh = model->meshSoftSkinList[index];
        if (!mesh)
            continue;
        const int headIndex = SkinNodeIndex(model, mesh, g_head.node);
        if (headIndex < 0)
            continue;
        HeadVertexMask mask;
        if (BuildHeadVertexMask(mesh, headIndex, mask) && !mask.isHead.empty())
            masks.push_back(mask);
    }
}

static const HeadVertexMask* FindVertexMask(
    const std::vector<HeadVertexMask>& masks,
    const Gothic_II_Addon::zCMeshSoftSkin* mesh)
{
    for (const HeadVertexMask& mask : masks) {
        if (mask.mesh == mesh)
            return &mask;
    }
    return nullptr;
}

// Remembers the original indices of every submesh that contains anything of
// the head, and leaves out the triangles that touch it.
static void RebuildHeadMeshMask(Gothic_II_Addon::zCModel* model) {
    std::vector<HeadVertexMask> masks;
    BuildHeadVertexMasks(model, masks);
    if (masks.empty())
        return;

    const int numMeshes = model->meshSoftSkinList.GetNumInList();
    for (int index = 0; index < numMeshes; ++index) {
        Gothic_II_Addon::zCMeshSoftSkin* mesh = model->meshSoftSkinList[index];
        const HeadVertexMask* mask = mesh ? FindVertexMask(masks, mesh) : nullptr;
        if (!mask)
            continue;
        for (int sub = 0; sub < mesh->numSubMeshes; ++sub) {
            Gothic_II_Addon::zCProgMeshProto::zCSubMesh& subMesh =
                mesh->subMeshList[sub];
            const int count = subMesh.triList.GetNum();
            const Gothic_II_Addon::zCProgMeshProto::zTPMTriangle* triangles =
                subMesh.triList.GetArray();
            if (count <= 0 || !triangles)
                continue;

            bool touchesHead = false;
            for (int i = 0; i < count && !touchesHead; ++i) {
                for (int corner = 0; corner < 3; ++corner) {
                    if (IsHeadVertex(*mask, triangles[i].wedge[corner])) {
                        touchesHead = true;
                        break;
                    }
                }
            }
            if (!touchesHead)
                continue;

            MeshHeadMask headMask;
            headMask.subMesh = &subMesh;
            headMask.original.assign(triangles, triangles + count);
            g_meshHeadMask.push_back(headMask);
        }
    }
}

struct HeadMeshState {
    Gothic_II_Addon::zCModel* model = nullptr;
    bool masked = false;
    int frame = 0;
};
static HeadMeshState g_headMesh;

// Packs the triangles that touch the head to the end of every masked submesh
// and lowers the counter, so the renderer never sees them. Repeating it is
// harmless: the copy taken when the mask was built is the reference, not the
// array that has already been repacked.
static void UpdateHeadMesh(bool hide, Gothic_II_Addon::zCModel* model) {
    if (!hide || !model || !g_head.node) {
        if (g_headMesh.masked) {
            RestoreMeshIndices();
            g_headMesh.masked = false;
            g_headMesh.model = nullptr;
        }
        return;
    }

    // The weights only change with the armor, so the masks are rebuilt when
    // the model does, not every frame.
    if (g_headMesh.model != model) {
        RestoreMeshIndices();
        RebuildHeadMeshMask(model);
        g_headMesh.masked = !g_meshHeadMask.empty();
        g_headMesh.model = model;
        g_headMesh.frame = 0;
    }
    if (!g_headMesh.masked)
        return;

    std::vector<HeadVertexMask> masks;
    BuildHeadVertexMasks(model, masks);
    if (masks.empty())
        return;

    for (const MeshHeadMask& headMask : g_meshHeadMask) {
        Gothic_II_Addon::zCProgMeshProto::zCSubMesh* subMesh =
            headMask.subMesh;
        if (!subMesh)
            continue;
        if (subMesh->triList.GetNum() != (int)headMask.original.size())
            continue;
        Gothic_II_Addon::zCProgMeshProto::zTPMTriangle* triangles =
            subMesh->triList.GetArray();
        if (!triangles)
            continue;

        // The mesh this submesh belongs to.
        const HeadVertexMask* mask = nullptr;
        const int numMeshes = model->meshSoftSkinList.GetNumInList();
        for (int index = 0; index < numMeshes && !mask; ++index) {
            Gothic_II_Addon::zCMeshSoftSkin* mesh =
                model->meshSoftSkinList[index];
            if (!mesh)
                continue;
            for (int sub = 0; sub < mesh->numSubMeshes; ++sub) {
                if (&mesh->subMeshList[sub] != subMesh)
                    continue;
                mask = FindVertexMask(masks, mesh);
                break;
            }
        }
        if (!mask)
            continue;

        // Triangles that touch the head are packed to the end of the array,
        // the rest keep their order, and the counter is lowered to the number
        // that is left - so the renderer never reaches them.
        const int count = (int)headMask.original.size();
        int kept = 0;
        for (int index = 0; index < count; ++index) {
            const Gothic_II_Addon::zCProgMeshProto::zTPMTriangle& triangle =
                headMask.original[index];
            bool touchesHead = false;
            for (int corner = 0; corner < 3; ++corner) {
                if (IsHeadVertex(*mask, triangle.wedge[corner])) {
                    touchesHead = true;
                    break;
                }
            }
            if (touchesHead)
                continue;
            if (kept != index)
                triangles[kept] = triangle;
            ++kept;
        }
        if (kept == count)
            continue;
        subMesh->triList.SetNumInArray(kept);
    }
}

// Puts the index buffers back even when the model is gone.
static void ResetHeadMeshState() {
    RestoreMeshIndices();
    g_headMesh.masked = false;
    g_headMesh.model = nullptr;
    g_headMesh.frame = 0;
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

// Whatever the engine does to the visual during the frame, it is undone right
// before the world renders, and the values are put back right after the call,
// so the engine keeps seeing its own state and the savegames stay clean.
// zCWorld::Render is a plain non-virtual method, so its address is stable and
// it is the last thing that touches the vobs before they are drawn.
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
    if (!g_nativeFirstPersonActive || !npc) {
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
    npc->showVisual = showVisual;
    npc->visualAlphaEnabled = alphaEnabled ? 1 : 0;
    npc->visualAlpha = alpha;
    if (model) {
        model->isVisible = modelVisible;
        model->m_bDrawHandVisualsOnly = handsOnly;
    }
}

// Low-pass state of the horizontal yaw direction.
static bool g_yawValid = false;
static float g_yawX = 0.0f;
static float g_yawZ = 0.0f;
static float g_yawInfluence = 0.1f; // g_yawInfluenceMovement, before the options load

static float YawInfluenceTarget(Gothic_II_Addon::oCNpc* npc) {
    if (npc->interactMob)
        return kYawInfluenceMobsi;
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE)
        return kYawInfluenceCombat;
    return g_yawInfluenceMovement;
}

// Blend time of the weight: the movement weight twists with the animation, so
// it gets a longer one.
static float YawInfluenceTime(Gothic_II_Addon::oCNpc* npc) {
    if (npc->GetWeaponMode() != Gothic_II_Addon::NPC_WEAPON_NONE)
        return kYawInfluenceTime;
    return kYawInfluenceMovementTime;
}

// The bone the yaw follows. Mobsi poses (a bench, a bed, a ladder) turn the
// whole body, and the root bone is the one the engine rotates there, so the
// mobsi parent is configurable. Everywhere else the root bone is the walk
// cycle, which is exactly what a first-person view must not follow.
static Gothic_II_Addon::zCModelNodeInst* YawBoneTarget(
    Gothic_II_Addon::oCNpc* npc,
    Gothic_II_Addon::zCModel* model)
{
    if (npc->interactMob && model) {
        Gothic_II_Addon::zCModelNodeInst* node = g_mobsiParentNode;
        if (node)
            return node;
    }
    return g_head.rootNode;
}

// ---------------------------------------------------------------------------
// Turning away from the body
// ---------------------------------------------------------------------------
// Inside the first-person camera the view is the body: the engine only turns
// the hero, the bone follows it, so the mouse cannot look anywhere the body is
// not facing. Everything below cuts the view loose from the body.
//
// g_viewYawDegrees is the angle the view is turned by, clockwise (to the
// right) as seen from above, relative to the bone direction. It stays 0 while
// the player walks, so the body always ends up facing where the player looks,
// and it is unwound while the player moves.
static float g_viewYawDegrees = 0.0f;
static float g_viewYawReturnPending = 0.0f;
static bool g_movingLastFrame = false;

// Look back: 0 while the look key is released, grows to 1 while it is held.
static float g_lookWeight = 0.0f;
static bool g_lookPitchReset = false;

// GAME_LOOK in the original game is the "look around while standing" key; no
// stock binding uses it in the addon, so it is not read here.
//
// Everything below is measured relative to the bone direction of the view, so
// it survives a hero turn by the engine and by the plugin alike.


static float NormalizeDegrees(float degrees) {
    while (degrees > 180.0f) degrees -= 360.0f;
    while (degrees <= -180.0f) degrees += 360.0f;
    return degrees;
}

// ---------------------------------------------------------------------------
// Whether the player is moving
// ---------------------------------------------------------------------------
// Movement is measured from the position of the hero over time, not from the
// animation state: what decides whether the mouse turns the hero or the view
// is whether the trainer consumes the hero facing, and a hero pushed by a
// walk trigger or sliding down a slope is moving without an input.
static Gothic_II_Addon::zVEC3 g_lastPlayerPosition;
static bool g_lastPlayerPositionValid = false;
static float g_idleSeconds = 0.0f;
static const float kIdleDelay = 0.05f;        // seconds below the speed
static const float kIdleSpeed = 4.0f;         // cm per second

static float g_playerSpeed = 0.0f;

// Called once per frame, before the inputs are read.
static bool PlayerIsMoving(float deltaTime) {
    Gothic_II_Addon::oCNpc* npc = Gothic_II_Addon::player;
    if (!npc)
        return false;
    const Gothic_II_Addon::zVEC3 position = npc->GetPositionWorld();
    if (!g_lastPlayerPositionValid || deltaTime <= 0.0f) {
        g_lastPlayerPosition = position;
        g_lastPlayerPositionValid = true;
        g_idleSeconds = 0.0f;
        g_playerSpeed = 0.0f;
        return false;
    }
    const float dx = position[VX] - g_lastPlayerPosition[VX];
    const float dy = position[VY] - g_lastPlayerPosition[VY];
    const float dz = position[VZ] - g_lastPlayerPosition[VZ];
    g_lastPlayerPosition = position;
    g_playerSpeed = std::sqrt(dx * dx + dy * dy + dz * dz) / deltaTime;

    if (g_playerSpeed > kIdleSpeed)
        g_idleSeconds = 0.0f;
    else
        g_idleSeconds += deltaTime;
    return g_idleSeconds < kIdleDelay;
}

static void ResetMovementState() {
    g_lastPlayerPositionValid = false;
    g_idleSeconds = 0.0f;
    g_playerSpeed = 0.0f;
    g_lastPlayerPosition = Gothic_II_Addon::zVEC3(0.0f, 0.0f, 0.0f);
}

// ---------------------------------------------------------------------------
// Mouse balance between the axes
// ---------------------------------------------------------------------------
// The horizontal turn of this frame, in degrees to the right.
static float g_horizontalTurnDegrees = 0.0f;

// Degrees the view has to turn to the right for the horizontal mouse of this
// frame, so that the horizontal and the vertical axis turn equally fast.
//
// The vertical axis is the reference: it is kMouseDegreesPerUnit per mouse
// unit and is added to the pitch directly. The horizontal axis is never
// applied directly while the view is on the body - there the engine turns the
// hero by the whole horizontal mouse, and the view simply follows. Once the
// view is cut loose from the body that engine turn is still there, so the
// plugin's own turn has to cancel it out and replace it with the vertical
// scale:
//
//     view turn = (vertical scale) * mouseX - (engine hero turn)
//
// The engine hero turn is not the mouse but the mouse times the sensitivity of
// the game, which the engine stores in zCInput. Using it here is what keeps the
// two axes equal at every sensitivity the player picks, instead of assuming
// that one mouse unit means the same to both.
static void UpdateHorizontalTurn(float mouseX, bool free) {
    if (!free) {
        g_horizontalTurnDegrees = mouseX * kMouseDegreesPerUnit;
        return;
    }

    const float pitchDegrees = mouseX * kMouseDegreesPerUnit;
    if (!Gothic_II_Addon::zinput) {
        g_horizontalTurnDegrees = pitchDegrees;
        return;
    }
    float sensitivityX = 0.0f;
    float sensitivityY = 0.0f;
    Gothic_II_Addon::zinput->GetMouseSensitivity(sensitivityX, sensitivityY);
    (void)sensitivityY; // the vertical axis is the one this balances against
    if (!std::isfinite(sensitivityX) || sensitivityX <= 0.0f) {
        g_horizontalTurnDegrees = pitchDegrees;
        return;
    }
    g_horizontalTurnDegrees = pitchDegrees - mouseX * sensitivityX;
}

// How much the body has to be turned so the view can go further. True when the
// limit is off.
static bool FreeRotationLimited() {
    return g_freeRotationDegrees > 0.0f;
}

static float FreeRotationLimitRadians() {
    const float degrees = g_freeRotationDegrees - kFreeRotationMargin;
    return (degrees > 0.0f ? degrees : 0.0f) * kPiValue / 180.0f;
}

// Brings the angle back inside the limit. The part that does not fit is
// returned (in radians) so the caller can turn the body by it instead.
static float ConstrainViewYaw(float& yaw, float limit) {
    if (yaw > limit) {
        const float excess = yaw - limit;
        yaw = limit;
        return excess;
    }
    if (yaw < -limit) {
        const float excess = yaw + limit;
        yaw = -limit;
        return excess;
    }
    return 0.0f;
}

// Brings the look key state up to date. The key is only read while the plugin
// drives the view; if it is held down while the plugin is off, nothing sticks.
static void UpdateLookState(float deltaTime) {
    const bool held = LookKeyHeld();
    const float target = held ? 1.0f : 0.0f;
    if (deltaTime > 0.0f) {
        const float alpha = 1.0f - std::exp(-deltaTime / kLookStateTime);
        g_lookWeight += (target - g_lookWeight) * alpha;
    }
    else {
        g_lookWeight = target;
    }
    if (g_lookWeight < 1e-3f)
        g_lookWeight = 0.0f;
}

// The view relative to the body, as an angle in degrees turned to the right.
//
// While standing the mouse turns the view alone, and the body follows only
// when the view reaches the limit, so the camera turns independently of the
// body within the limit and identically to it beyond.
//
// While walking the view is unwound back in front of the body, and the body is
// never turned by the mouse at all: the hero turns in the direction he runs,
// so a body that follows the mouse would drag the run direction with it.
static void UpdateViewYaw(
    Gothic_II_Addon::oCNpc* npc,
    Gothic_II_Addon::zCModel* model,
    float deltaTime) {
    g_viewYawReturnPending = 0.0f;
    UpdateLookState(deltaTime);

    if (!FreeRotationLimited()) {
        g_viewYawDegrees = 0.0f;
        return;
    }

    g_viewYawDegrees = NormalizeDegrees(g_viewYawDegrees);

    if (g_movingLastFrame) {
        // Walking: the view is pulled back in front of the body. Nothing is
        // left to turn the hero by, the hero turns by the mouse himself.
        if (g_viewYawDegrees != 0.0f) {
            const float step = kFreeRotationReturnSpeed * deltaTime;
            if (g_viewYawDegrees > 0.0f)
                g_viewYawDegrees = g_viewYawDegrees > step
                    ? g_viewYawDegrees - step : 0.0f;
            else
                g_viewYawDegrees = g_viewYawDegrees < -step
                    ? g_viewYawDegrees + step : 0.0f;
        }
        return;
    }

    if (g_lookWeight > 0.0f) {
        // Look back: the view glides around behind the hero and back.
        const float target = kLookBackYawDegrees * g_lookWeight;
        if (deltaTime > 0.0f) {
            const float alpha = 1.0f - std::exp(-deltaTime / kLookStateTime);
            g_viewYawDegrees += (target - g_viewYawDegrees) * alpha;
        }
        else {
            g_viewYawDegrees = target;
        }
    }
    else {
        // Standing: the mouse turns the view, camera only.
        g_viewYawDegrees += g_horizontalTurnDegrees;
    }

    // Whatever does not fit into the limit is turned by the hero instead, so
    // the two cancel out and the view follows the mouse exactly.
    const float limit = FreeRotationLimitRadians();
    float yaw = g_viewYawDegrees * kPiValue / 180.0f;
    const float excess = ConstrainViewYaw(yaw, limit);
    g_viewYawDegrees = yaw * 180.0f / kPiValue;
    g_viewYawReturnPending = excess;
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

// Places the camera. Returns the angle in degrees the hero still has to be
// turned by (the part of the view angle that does not fit into the limit), or
// 0 when the camera is not bound to the head.
static float ApplyHeadCamera(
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
        g_viewYawDegrees = 0.0f;
        g_lookWeight = 0.0f;
        g_lookHeldTimer = 0.0f;
        g_movingLastFrame = false;
        ResetMovementState();
        return 0.0f;
    }

    // Already bound to the head, so the engine has nothing left to lead the
    // camera to. Done before the camera is read, so this frame is not dragged.
    FinishCameraLeadIn(camera);

    const float deltaTime = FrameDeltaTime();
    Gothic_II_Addon::zCModel* model = npc->GetModel();
    const bool moving = PlayerIsMoving(deltaTime);
    g_movingLastFrame = moving;
    UpdatePitchInput();
    UpdateHorizontalTurn(
        g_mouseYaw, g_freeRotationDegrees > 0.0f && !moving);
    UpdateLookKey(deltaTime);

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
    // the body facing when the bone is missing.
    Gothic_II_Addon::zCModelNodeInst* yawBone = YawBoneTarget(npc, model);
    if (yawBone) {
        // The bone's facing is rotated 90 degrees relative to the body.
        // Rotate it back (checked in game: the opposite sign looked backward).
        const Gothic_II_Addon::zVEC3 boneAt =
            npc->GetTrafoModelNodeToWorld(yawBone).GetAtVector();
        forward = Gothic_II_Addon::zVEC3(boneAt[VZ], 0.0f, -boneAt[VX]);
    }
    else {
        forward = npc->GetAtVectorWorld();
    }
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
            return 0.0f;
    }
    forward[VX] /= forwardLen;
    forward[VZ] /= forwardLen;

    // The view may be turned away from the body (free rotation) or even
    // around (look back). Both turn the camera only; the hook turns the body
    // by whatever does not fit into the limit.
    UpdateViewYaw(npc, model, deltaTime);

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

    // Turn the view away from the body. Clockwise seen from above, i.e.
    // towards the hero's right, which is the same sense the hero turn has.
    if (g_viewYawDegrees != 0.0f) {
        const float turn = g_viewYawDegrees * kPiValue / 180.0f;
        const float cs = std::cos(turn);
        const float sn = std::sin(turn);
        forward = Gothic_II_Addon::zVEC3(
            forward[VX] * cs - forward[VZ] * sn,
            0.0f,
            forward[VX] * sn + forward[VZ] * cs);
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
        return 0.0f;
    }
    forward = Gothic_II_Addon::zVEC3(
        g_yawX / smoothedLen, 0.0f, g_yawZ / smoothedLen);

    // Right: always right = up x forward (right-handed basis). The sign must
    // never be taken from the engine's right vector: during mobsi (bench, bed)
    // the engine camera yaw differs by more than 90 degrees, the dot product
    // flips and the basis becomes left-handed - the whole world renders inside
    // out (inverted normals, location culling everything as back-facing).
    Gothic_II_Addon::zVEC3 right(forward[VZ], 0.0f, -forward[VX]);

    // Pitch: rotate forward/up around the right axis. Positive pitch looks down.
    // While looking back, the look keys pitch the view at a steady speed, and
    // the first frame starts from straight ahead so the view swings around
    // instead of rising through the sky.
    if (g_lookWeight > 0.0f) {
        if (!g_lookPitchReset) {
            g_pitchDegrees = 0.0f;
            g_lookPitchReset = true;
        }
        g_pitchDegrees +=
            g_lookPitchDirection * (float)kLookBackPitchSpeed * deltaTime;
        if (g_pitchDegrees < kPitchMinDegrees) g_pitchDegrees = kPitchMinDegrees;
        if (g_pitchDegrees > kPitchMaxDegrees) g_pitchDegrees = kPitchMaxDegrees;
    }
    else {
        g_lookPitchReset = false;
    }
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
    const float forwardDistance =
        g_cameraForwardOffset + g_neckForwardMaximum * ComputeNeckFactor();
    const Gothic_II_Addon::zVEC3 basePos = ComputeCameraBasePosition(headPos);
    const Gothic_II_Addon::zVEC3 eyePos =
        basePos + forward * Gothic_II_Addon::zVEC3(forwardDistance);

    cameraWorld.SetRightVector(right);
    cameraWorld.SetUpVector(up);
    cameraWorld.SetAtVector(at);
    cameraWorld.SetTranslation(eyePos);
    camVob->SetTrafoObjToWorld(cameraWorld);

    return g_viewYawReturnPending * 180.0f / kPiValue;
}

static void __fastcall Hooked_zCAICamera_DoAI(
    Gothic_II_Addon::zCAICamera* camera,
    void* ignoredEdx,
    Gothic_II_Addon::zCVob* hostVob,
    int& state)
{
    static_cast<DoAIHookFunction>(*g_doAIHook)(camera, ignoredEdx, hostVob, state);
    const float heroTurn = ApplyHeadCamera(camera, hostVob);
    if (heroTurn == 0.0f)
        return;

    // The view wanted to turn further than the limit allows. The view itself
    // is already clamped, so the hero is turned by the rest: the view and the
    // body move together, and the total turn is exactly what the player asked
    // for. Rotating the hero here is the only way to do it from the plugin -
    // the engine's own mouse turn is consumed by the camera AI before this
    // runs, and stopping it would also stop the turn in every other mode.
    Gothic_II_Addon::oCNpc* npc = Gothic_II_Addon::player;
    if (npc)
        npc->RotateWorldY(heroTurn);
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

    // A bare address is a valid TInstance (it holds a void32).
    g_worldRenderHook = new CInvoke<WorldRenderFunction>(
        reinterpret_cast<void*>(static_cast<uintptr_t>(kWorldRenderAddress)),
        reinterpret_cast<void*>(&Hooked_zCWorld_Render),
        IVK_NORMAL);
    if (!CCallBack::IsHooked(const_cast<THookInfo&>(g_worldRenderHook->GetHookInfo()))) {
        delete g_worldRenderHook;
        g_worldRenderHook = nullptr;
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

// Choice options. The engine stores a choicebox as the index of the selected
// entry, the plugin maps the index to a value.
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

int Change_XBipRotation(Gothic_II_Addon::zCOptionEntry& entry) {
    g_yawInfluenceMovement =
        (float)ChoiceIndex(entry, kYawInfluenceMovementSteps) * 0.1f;
    return 0;
}

int Change_XRotationMobParent(Gothic_II_Addon::zCOptionEntry& entry) {
    g_mobsiParent = ChoiceIndex(entry, kMobsiParentCount);
    RefreshMobsiParentNode(
        Gothic_II_Addon::player ? Gothic_II_Addon::player->GetModel() : nullptr);
    return 0;
}

int Change_XFreeRotation(Gothic_II_Addon::zCOptionEntry& entry) {
    g_freeRotationDegrees =
        (float)ChoiceIndex(entry, kFreeRotationSteps) * 10.0f;
    return 0;
}

// On a new game / a load the state of the previous world is invalid: the yaw
// filter must snap instead of gliding from the old direction.
static void ResetLoadState() {
    g_nativeFirstPersonActive = false;
    g_viewYawDegrees = 0.0f;
    g_lookWeight = 0.0f;
    g_lookHeldTimer = 0.0f;
    ResetMovementState();
    ResetHeadState();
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
    options->InsertChangeHandler("zFirtsPerson", "XBipRotation", Change_XBipRotation);
    options->InsertChangeHandler("zFirtsPerson", "XRotationMobParent", Change_XRotationMobParent);
    options->InsertChangeHandler("zFirtsPerson", "XFreeRotation", Change_XFreeRotation);

    g_pluginEnabled = options->ReadInt("zFirtsPerson", "Enabled", 1) != 0;
    g_cameraHeightOffset = LoadSlider("kCameraHeightOffset", kHeightSpec);
    g_neckForwardMaximum = LoadSlider("kNeckForwardMaximum", kNeckSpec);
    g_cameraForwardOffset = LoadSlider("kCameraForwardOffset", kForwardSpec);
    g_horizontalFovDegrees = LoadSlider("kHorizontalFovDegrees", kFovSpec);

    g_nearClipEnabled = options->EntryExists("zFirtsPerson", "kNearClipZ") != 0;
    if (g_nearClipEnabled)
        g_nearClipZ = LoadSlider("kNearClipZ", kNearSpec);

    g_yawInfluenceMovement =
        (float)LoadChoice("XBipRotation", kYawInfluenceMovementSteps, 1) * 0.1f;
    g_mobsiParent = LoadChoice("XRotationMobParent", kMobsiParentCount, 0);
    g_freeRotationDegrees =
        (float)LoadChoice("XFreeRotation", kFreeRotationSteps, 0) * 10.0f;
}
void Game_Exit() {
    if (g_nativeFirstPersonActive)
        SetNativeFirstPerson(false);
    ResetHeadState();
}
void Game_PreLoop() {}
void Game_Loop() {
    InstallDoAIHook();
    InstallRenderHook();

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
