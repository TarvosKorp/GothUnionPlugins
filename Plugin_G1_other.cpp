// zFirtsPerson: Gothic I first-person camera plugin adapted to the GothUnionPlugins Union SDK.
// Original implementation: Gustavo Moreira, G1FirstPerson (MIT License).
// Adaptation: Union::Hook -> UnionCore::CInvoke; C++17-only syntax removed for the existing MSVC project.
#pragma warning(disable: 4005)

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifndef G1FP_VERSION
#define G1FP_VERSION "2.3.0"
#endif

int GetGameVersion()
{
    const HMODULE module = GetModuleHandleA(nullptr);
    if (!module) return 0;
    const unsigned char* bytecode = reinterpret_cast<const unsigned char*>(module) + 0x1000;
    const unsigned char expected[] = { 0xC7, 0x05, 0xEC, 0xE0, 0x85, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3 };
    return std::memcmp(bytecode, expected, sizeof(expected)) == 0 ? Engine_G1 : 0;
}

// Literal BIP01 HEAD camera for Gothic I Classic 1.08k_mod.
//
// The only per-frame camera writer is the post-original zCAICamera::DoAI
// detour. It assigns:
//
//   cameraWorld =
//       controlYawWorld
//       * attenuatedAnimatedHeadRotation
//       * localPitchRotation
//
// Only the animated head offset relative to the unsmoothed player world
// position is interpolated. Mouse X remains owned by Gothic, and the plugin's
// accumulated mouse pitch is never smoothed.

#pragma once

namespace Gothic_I_Classic {
namespace FirstPerson
{
	namespace
	{
		constexpr DWORD SupportedTimeDateStamp = 0x3CCE9C48;
		constexpr DWORD SupportedImageSize = 0x0066F000;
		constexpr DWORD SupportedImageBase = 0x00400000;
		constexpr size_t DoAIVtableSlot = 4;
		constexpr float DegreesToRadians =
			0.01745329251994329577f;
		constexpr float RadiansToDegrees =
			57.295779513082320876f;
		// Gothic's own horizontal path multiplies GetMousePos X by 0.1
		// and then by 2 before turning the player.
		constexpr float MouseDegreesPerInputUnit = 0.2f;
		constexpr float FovToleranceDegrees = 0.01f;
		constexpr int FovCorrectionLogLimit = 8;
		constexpr int SmoothingDebugLogLimit = 120;
		constexpr int RotationDebugLogLimit = 120;
		constexpr float MillisecondsToSeconds = 0.001f;
		constexpr float CameraHeightOffsetLimit = 50.0f;
		constexpr float CameraForwardOffsetLimit = 20.0f;
		constexpr float NeckForwardMaximumLimit = 20.0f;
		constexpr float HorizontalForwardEpsilon = 0.0001f;
		constexpr ULONGLONG ConsumptionTrackerGraceMilliseconds = 750;
		constexpr int SafeInteractionExitGraceFramesLimit = 60;
		constexpr float PositionDebugThreshold = 0.25f;
		constexpr float RotationDebugThresholdDegrees = 0.25f;
		constexpr float Pi = 3.14159265358979323846f;
		constexpr float TwoPi = 6.28318530717958647692f;
		constexpr uintptr_t EVDrinkAddress = 0x006AD750;

		struct Configuration
		{
			int toggleKey = KEY_G;
			float mouseSensitivityY = 1.0f;
			bool invertMouseY = false;
			float pitchMinimum = -85.0f;
			float pitchMaximum = 85.0f;
			bool resetPitchOnEnable = true;
			float horizontalFov = 120.0f;
			bool applyFov = true;
			bool showBody = true;
			bool hideHead = true;
			bool hideHeadAttachments = true;
			float cameraHeightOffset = 9.0f;
			float cameraForwardOffset = 2.0f;
			bool enableNeckCompensation = true;
			float neckForwardStartPitch = 15.0f;
			float neckForwardFullPitch = 75.0f;
			float neckForwardMaximum = 15.0f;
			bool enablePositionSmoothing = true;
			float positionSmoothingTime = 0.090f;
			float headPositionInfluence = 0.18f;
			float maximumPositionLag = 2.0f;
			float teleportSnapDistance = 50.0f;
			bool enableHeadRotationSmoothing = true;
			float headYawInfluence = 0.05f;
			float headPitchInfluence = 0.08f;
			float headRollInfluence = 0.0f;
			float rotationSmoothingTime = 0.070f;
			bool keepFirstPersonWhileEating = true;
			bool keepFirstPersonWhileDrinking = true;
			bool keepFirstPersonWhileUsingPotions = true;
			bool keepFirstPersonWhileSmoking = true;
			bool keepFirstPersonWhileUsingMaps = true;
			bool keepFirstPersonWhileUsingContainers = true;
			bool keepFirstPersonWhileCooking = true;
			bool keepFirstPersonWhileSitting = true;
			bool keepFirstPersonWhileUsingWaterPipe = true;
			bool keepFirstPersonWhileSleeping = true;
			int safeInteractionExitGraceFrames = 6;
			bool showPitchDebug = false;
			bool showSmoothingDebug = false;
			bool showRotationDebug = false;
			bool showBodyDebug = false;
			bool showInteractionDebug = false;
		};

		template <typename T>
		T ClampValue(const T& value, const T& lower, const T& upper)
		{
			return value < lower ? lower : (value > upper ? upper : value);
		}

		enum class ConsumptionKind
		{
			NoneValue,
			Eating,
			Drinking,
			Potion,
			Other
		};

		enum class SafeInteractionType
		{
			NoneValue,
			Pickup,
			Food,
			Drink,
			Potion,
			Smoking,
			Map,
			Container,
			Cooking,
			Sitting,
			WaterPipe,
			Sleeping
		};

		struct ConsumptionTracker
		{
			oCNpc* owner = nullptr;
			oCItem* item = nullptr;
			ConsumptionKind kind = ConsumptionKind::NoneValue;
			int instance = -1;
			int mainFlag = 0;
			int flags = 0;
			int messageState = -1;
			ULONGLONG lastSeen = 0;
			char name[128] = {};
		};

		struct SafeInteractionState
		{
			bool active = false;
			SafeInteractionType type = SafeInteractionType::NoneValue;
			oCNpc* owner = nullptr;
			const void* object = nullptr;
			unsigned long long startFrame = 0;
			unsigned long long lastConfirmedFrame = 0;
			unsigned long long exitCandidateFrame = 0;
			int stableExitFrames = 0;
			int instance = -1;
			int mainFlag = 0;
			int flags = 0;
			char objectClass[64] = {};
			char scheme[64] = {};
			char itemName[128] = {};
		};

		enum class PlayerVisualMode
		{
			NoneValue,
			EntireBody,
			SelectiveHead
		};

		struct HiddenHeadAttachment
		{
			// Owns one zCObject reference while the vob is hidden.
			zCVob* vob = nullptr;
			bool originalVisibility = true;
		};

		struct BodyDebugSnapshot
		{
			bool initialized = false;
			int bodyState = 0;
			oCNpc* owner = nullptr;
			zCModel* model = nullptr;
			zCModelNodeInst* headNode = nullptr;
			zCVisual* currentHeadVisual = nullptr;
			zCVisual* originalHeadVisual = nullptr;
			bool headVisualResolved = false;
			bool headHiddenByPlugin = false;
			bool fullBodyHiddenByPlugin = false;
			bool playerVisible = true;
			bool visualAlphaEnabled = false;
			float visualAlpha = 1.0f;
			bool idle = false;
		};

		struct PositionFrame
		{
			zVEC3 playerPosition;
			zVEC3 headPosition;
			zVEC3 headOffset;
			zVEC3 targetOffset;
			zVEC3 smoothedOffset;
			float deltaTime = 0.0f;
			float alpha = 1.0f;
			float lag = 0.0f;
			bool snapped = false;
			const char* snapReason = nullptr;
		};

		struct PositionDebugSnapshot
		{
			bool initialized = false;
			zVEC3 headOffset;
			zVEC3 targetOffset;
			zVEC3 smoothedOffset;
		};

		struct RotationFrame
		{
			float measuredYaw = 0.0f;
			float measuredPitch = 0.0f;
			float measuredRoll = 0.0f;
			float targetYaw = 0.0f;
			float targetPitch = 0.0f;
			float targetRoll = 0.0f;
			float appliedYaw = 0.0f;
			float appliedPitch = 0.0f;
			float appliedRoll = 0.0f;
			float deltaTime = 0.0f;
			float alpha = 1.0f;
			bool snapped = false;
			const char* snapReason = nullptr;
		};

		struct RotationDebugSnapshot
		{
			bool initialized = false;
			float measuredYaw = 0.0f;
			float measuredPitch = 0.0f;
			float measuredRoll = 0.0f;
			float appliedYaw = 0.0f;
			float appliedPitch = 0.0f;
			float appliedRoll = 0.0f;
		};

		struct NeckFrame
		{
			zVEC3 horizontalForward;
			float factor = 0.0f;
			float dynamicDistance = 0.0f;
			bool usedFallback = false;
		};

		struct InteractionDebugSnapshot
		{
			bool initialized = false;
			bool hardSuspension = false;
			bool requested = false;
			bool applied = false;
			int effectiveType = 0;
		};

		struct SafeInteractionFrameContext
		{
			oCNpc* owner = nullptr;
			oCItem* item = nullptr;
			oCMobInter* mob = nullptr;
			oCMobContainer* container = nullptr;
			int fullBodyState = 0;
			int bodyState = 0;
			int aiState = 0;
			int actionMode = -1;
			int weaponMode = 0;
			int itemInstance = -1;
			int itemMainFlag = 0;
			int itemFlags = 0;
			SafeInteractionType rawType = SafeInteractionType::NoneValue;
			SafeInteractionType effectiveType = SafeInteractionType::NoneValue;
			bool rawRecognized = false;
			bool rawEnabled = false;
			bool rawUnknownInteraction = false;
			bool interactionAnimationActive = false;
			bool interactionBlocked = false;
			bool inventoryBlocked = false;
			bool safeInteractionWhitelisted = false;
			bool hardSuspension = false;
			char objectClass[64] = {};
			char scheme[64] = {};
			char itemName[128] = {};
			char activeAnimations[384] = {};
		};

		enum class BlockReason
		{
			NoneValue,
			NotRequested,
			IncompatibleExecutable,
			HookUnavailable,
			Loading,
			Saving,
			Paused,
			Menu,
			GameUnavailable,
			PlayerUnavailable,
			CameraUnavailable,
			HeadNodeUnavailable,
			DifferentWorld,
			CameraTarget,
			Cutscene,
			Dialogue,
			Inventory,
			Interaction,
			UnsafeBodyState,
			PlayerIncapacitated
		};

		using DoAIHookFunction =
			void(__fastcall*)(zCAICamera*, void*, zCVob*, int&);
		using EVDrinkHookFunction =
			int(__fastcall*)(oCNpc*, void*, oCMsgUseItem*);

		Configuration config;
		bool initialized = false;
		bool compatibleExecutable = false;
		bool requested = false;
		bool applied = false;
		bool loading = false;
		bool saving = false;
		bool paused = false;
		bool menu = false;
		bool haveOriginalFov = false;
		bool originalBodyVisibility = true;
		bool originalBodyAlphaEnabled = false;
		float originalBodyAlpha = 1.0f;
		bool selectiveBodyStateCaptured = false;
		bool headVisualResolved = false;
		bool headHiddenByPlugin = false;
		bool fullBodyHiddenByPlugin = false;
		bool nativeBodyFadeCorrectionActive = false;
		bool nativeFirstPersonEnabled = false;
		bool headFrameSuspensionLogged = false;
		int literalFrame = 0;
		int pitchInputFrame = 0;
		int fovCorrectionCount = 0;
		int fovCorrectionLogsWritten = 0;
		int smoothingDebugFrames = 0;
		int rotationDebugFrames = 0;
		BlockReason lastReason = BlockReason::NotRequested;
		float pitchDegrees = 0.0f;
		float pitchBeforeClamp = 0.0f;
		float lastMouseDeltaY = 0.0f;
		float targetFovH = 0.0f;
		float targetFovV = 0.0f;
		float targetAspect = 0.0f;
		bool positionSmoothingInitialized = false;
		zVEC3 smoothedHeadOffset;
		zVEC3 previousPlayerPosition;
		zVEC3 previousHeadPosition;
		const char* pendingPositionResetReason = "plugin initialization";
		bool headRotationSmoothingInitialized = false;
		float smoothedHeadYawRadians = 0.0f;
		float smoothedHeadPitchRadians = 0.0f;
		float smoothedHeadRollRadians = 0.0f;
		const char* pendingRotationResetReason = "plugin initialization";
		bool lastHorizontalForwardValid = false;
		zVEC3 lastHorizontalForward;
		ConsumptionTracker consumptionTracker;
		SafeInteractionState safeInteraction;
		SafeInteractionFrameContext safeInteractionFrameContext;
		unsigned long long gameFrame = 0;

		char moduleDirectory[MAX_PATH] = {};
		char configurationPath[MAX_PATH] = {};
		char logPath[MAX_PATH] = {};

		zCAICamera* activeCamera = nullptr;
		zCVob* activeCameraVob = nullptr;
		zCCamera* activeRenderCamera = nullptr;
		oCNpc* activePlayer = nullptr;
		oCNpc* visualOwner = nullptr;
		zCModel* visualModel = nullptr;
		zCModelNodeInst* visualHeadNode = nullptr;
		zCModelNodeInst* visualHelmetNode = nullptr;
		zCModelNodeInst* visualJawsNode = nullptr;
		zCVisual* originalHeadVisual = nullptr;
		bool visualOwnerRetained = false;
		PlayerVisualMode playerVisualMode = PlayerVisualMode::NoneValue;
		std::vector<HiddenHeadAttachment> hiddenHeadAttachments;
		BodyDebugSnapshot bodyDebugSnapshot;
		PositionDebugSnapshot positionDebugSnapshot;
		RotationDebugSnapshot rotationDebugSnapshot;
		InteractionDebugSnapshot interactionDebugSnapshot;
		zCModel* cachedModel = nullptr;
		zCModelNodeInst* cachedHeadNode = nullptr;
		oCNpc* smoothedPositionOwner = nullptr;
		zCModel* smoothedPositionModel = nullptr;
		zCModelNodeInst* smoothedPositionHeadNode = nullptr;
		oCNpc* pitchOwner = nullptr;
		float originalFovH = 0.0f;
		float originalFovV = 0.0f;
		void* hookedDoAIEntry = nullptr;
		bool interactionHookAttempted = false;
		CInvoke<DoAIHookFunction>* doAIHook = nullptr;
		CInvoke<EVDrinkHookFunction>* evDrinkHook = nullptr;

		bool IsReadableMemory(const void* pointer, size_t size);
		template <typename T>
		bool IsReadable(const T* pointer);
		void Log(const char* format, ...);
		void TrackConsumptionMessage(
			oCNpc* owner,
			oCMsgUseItem* message);
		void CollectActiveAnimationNames(
			oCNpc* owner,
			char* destination,
			size_t capacity);

		int __fastcall Hooked_oCNpc_EV_Drink(
			oCNpc* owner,
			void* ignoredEdx,
			oCMsgUseItem* message)
		{
			TrackConsumptionMessage(owner, message);
			return static_cast<EVDrinkHookFunction>(*evDrinkHook)(
				owner,
				ignoredEdx,
				message);
		}

		void __fastcall Hooked_zCAICamera_DoAI(
			zCAICamera* camera,
			void* ignoredEdx,
			zCVob* hostVob,
			int& state);
		int __fastcall Hooked_oCNpc_EV_Drink(
			oCNpc* owner,
			void* ignoredEdx,
			oCMsgUseItem* message);
		bool IsReadableMemory(const void* pointer, size_t size)
		{
			if (!pointer || size == 0)
				return false;

			MEMORY_BASIC_INFORMATION information = {};
			if (VirtualQuery(pointer, &information, sizeof(information)) !=
				sizeof(information))
				return false;

			if (information.State != MEM_COMMIT ||
				(information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
				return false;

			const DWORD protection = information.Protect & 0xFF;
			const bool readable =
				protection == PAGE_READONLY ||
				protection == PAGE_READWRITE ||
				protection == PAGE_WRITECOPY ||
				protection == PAGE_EXECUTE_READ ||
				protection == PAGE_EXECUTE_READWRITE ||
				protection == PAGE_EXECUTE_WRITECOPY;
			if (!readable)
				return false;

			const auto start = reinterpret_cast<uintptr_t>(pointer);
			const auto regionStart =
				reinterpret_cast<uintptr_t>(information.BaseAddress);
			const auto regionEnd = regionStart + information.RegionSize;
			return start >= regionStart && size <= regionEnd - start;
		}

		template <typename T>
		bool IsReadable(const T* pointer)
		{
			return IsReadableMemory(pointer, sizeof(T));
		}

		bool IsExecutableAddress(const void* pointer)
		{
			if (!pointer)
				return false;

			MEMORY_BASIC_INFORMATION information = {};
			if (VirtualQuery(pointer, &information, sizeof(information)) !=
				sizeof(information))
				return false;

			const DWORD protection = information.Protect & 0xFF;
			return information.State == MEM_COMMIT &&
				(information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
				(protection == PAGE_EXECUTE ||
					protection == PAGE_EXECUTE_READ ||
					protection == PAGE_EXECUTE_READWRITE ||
					protection == PAGE_EXECUTE_WRITECOPY);
		}

		void JoinPath(
			char* destination,
			size_t capacity,
			const char* directory,
			const char* fileName)
		{
			_snprintf_s(
				destination,
				capacity,
				_TRUNCATE,
				"%s\\%s",
				directory,
				fileName);
		}

		void ResolveModuleDirectory()
		{
			HMODULE module = nullptr;
			GetModuleHandleExA(
				GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
					GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCSTR>(&initialized),
				&module);

			char modulePath[MAX_PATH] = {};
			if (!module ||
				GetModuleFileNameA(module, modulePath, MAX_PATH) == 0)
			{
				GetCurrentDirectoryA(MAX_PATH, modulePath);
			}
			else
			{
				char* separator = std::strrchr(modulePath, '\\');
				if (separator)
					*separator = '\0';
			}

			strncpy_s(moduleDirectory, modulePath, _TRUNCATE);
			JoinPath(
				configurationPath,
				MAX_PATH,
				moduleDirectory,
				"G1FirstPerson.ini");
			JoinPath(logPath, MAX_PATH, moduleDirectory, "G1FirstPerson.log");
		}

		void Log(const char* format, ...)
		{
			if (logPath[0] == '\0')
				return;

			char message[2048] = {};
			va_list arguments;
			va_start(arguments, format);
			_vsnprintf_s(
				message,
				sizeof(message),
				_TRUNCATE,
				format,
				arguments);
			va_end(arguments);

			SYSTEMTIME time = {};
			GetLocalTime(&time);

			char line[2200] = {};
			_snprintf_s(
				line,
				sizeof(line),
				_TRUNCATE,
				"[%04u-%02u-%02u %02u:%02u:%02u] %s\r\n",
				time.wYear,
				time.wMonth,
				time.wDay,
				time.wHour,
				time.wMinute,
				time.wSecond,
				message);

			HANDLE file = CreateFileA(
				logPath,
				FILE_APPEND_DATA,
				FILE_SHARE_READ | FILE_SHARE_WRITE,
				nullptr,
				OPEN_ALWAYS,
				FILE_ATTRIBUTE_NORMAL,
				nullptr);
			if (file == INVALID_HANDLE_VALUE)
				return;

			DWORD written = 0;
			WriteFile(
				file,
				line,
				static_cast<DWORD>(std::strlen(line)),
				&written,
				nullptr);
			CloseHandle(file);
		}

		const char* GetBlockReasonText(BlockReason reason)
		{
			switch (reason)
			{
			case BlockReason::NoneValue:
				return "ready";
			case BlockReason::NotRequested:
				return "disabled by user";
			case BlockReason::IncompatibleExecutable:
				return "unsupported executable";
			case BlockReason::HookUnavailable:
				return "post-DoAI hook unavailable";
			case BlockReason::Loading:
				return "loading or changing level";
			case BlockReason::Saving:
				return "saving";
			case BlockReason::Paused:
				return "paused";
			case BlockReason::Menu:
				return "menu";
			case BlockReason::GameUnavailable:
				return "game or world unavailable";
			case BlockReason::PlayerUnavailable:
				return "player unavailable";
			case BlockReason::CameraUnavailable:
				return "camera unavailable";
			case BlockReason::HeadNodeUnavailable:
				return "BIP01 HEAD unavailable";
			case BlockReason::DifferentWorld:
				return "player belongs to another world";
			case BlockReason::CameraTarget:
				return "camera is targeting another vob";
			case BlockReason::Cutscene:
				return "cutscene camera";
			case BlockReason::Dialogue:
				return "dialogue camera";
			case BlockReason::Inventory:
				return "inventory";
			case BlockReason::Interaction:
				return "mob or item interaction";
			case BlockReason::UnsafeBodyState:
				return "unsafe player body state";
			case BlockReason::PlayerIncapacitated:
				return "player dead or unconscious";
			default:
				return "unknown";
			}
		}

		void SetReason(BlockReason reason)
		{
			if (reason == lastReason)
				return;

			lastReason = reason;
			if (requested)
				Log("First-person state: %s.", GetBlockReasonText(reason));
		}

		float ReadFloat(const char* section, const char* key, float defaultValue)
		{
			char fallback[64] = {};
			char value[64] = {};
			_snprintf_s(
				fallback,
				sizeof(fallback),
				_TRUNCATE,
				"%.3f",
				defaultValue);
			GetPrivateProfileStringA(
				section,
				key,
				fallback,
				value,
				static_cast<DWORD>(sizeof(value)),
				configurationPath);

			char* end = nullptr;
			const float parsed = std::strtof(value, &end);
			return end == value || !std::isfinite(parsed)
				? defaultValue
				: parsed;
		}

		void LoadConfiguration()
		{
			Configuration loaded;
			loaded.toggleKey = ClampValue(
				static_cast<int>(GetPrivateProfileIntA(
					"Controls",
					"ToggleKey",
					loaded.toggleKey,
					configurationPath)),
				1,
				255);
			loaded.mouseSensitivityY = ClampValue(
				ReadFloat(
					"Controls",
					"MouseSensitivityY",
					loaded.mouseSensitivityY),
				0.01f,
				10.0f);
			loaded.invertMouseY =
				GetPrivateProfileIntA(
					"Controls",
					"InvertMouseY",
					loaded.invertMouseY ? 1 : 0,
					configurationPath) != 0;
			loaded.pitchMinimum =
				ReadFloat(
					"Camera",
					"PitchMinimum",
					loaded.pitchMinimum);
			loaded.pitchMaximum =
				ReadFloat(
					"Camera",
					"PitchMaximum",
					loaded.pitchMaximum);
			if (loaded.pitchMinimum < -89.0f ||
				loaded.pitchMaximum > 89.0f ||
				loaded.pitchMinimum >= loaded.pitchMaximum)
			{
				Log(
					"Rejected pitch range %.1f..%.1f; using "
					"-85.0..85.0 degrees.",
					loaded.pitchMinimum,
					loaded.pitchMaximum);
				loaded.pitchMinimum = -85.0f;
				loaded.pitchMaximum = 85.0f;
			}
			loaded.resetPitchOnEnable =
				GetPrivateProfileIntA(
					"Camera",
					"ResetPitchOnEnable",
					loaded.resetPitchOnEnable ? 1 : 0,
					configurationPath) != 0;
			loaded.horizontalFov =
				ReadFloat(
					"Camera",
					"HorizontalFOV",
					loaded.horizontalFov);
			if (loaded.horizontalFov < 60.0f ||
				loaded.horizontalFov > 150.0f)
			{
				Log(
					"Rejected out-of-range horizontal FOV %.1f; "
					"using 120.0 degrees.",
					loaded.horizontalFov);
				loaded.horizontalFov = 120.0f;
			}
			loaded.applyFov =
				GetPrivateProfileIntA(
					"Camera",
					"ApplyFOV",
					loaded.applyFov ? 1 : 0,
					configurationPath) != 0;
			loaded.showBody =
				GetPrivateProfileIntA(
					"Camera",
					"ShowBody",
					loaded.showBody ? 1 : 0,
					configurationPath) != 0;
			loaded.hideHead =
				GetPrivateProfileIntA(
					"Camera",
					"HideHead",
					loaded.hideHead ? 1 : 0,
					configurationPath) != 0;
			loaded.hideHeadAttachments =
				GetPrivateProfileIntA(
					"Camera",
					"HideHeadAttachments",
					loaded.hideHeadAttachments ? 1 : 0,
					configurationPath) != 0;
			loaded.cameraHeightOffset = ClampValue(
				ReadFloat(
					"Camera",
					"CameraHeightOffset",
					loaded.cameraHeightOffset),
				-CameraHeightOffsetLimit,
				CameraHeightOffsetLimit);
			loaded.cameraForwardOffset = ClampValue(
				ReadFloat(
					"Camera",
					"CameraForwardOffset",
					loaded.cameraForwardOffset),
				-CameraForwardOffsetLimit,
				CameraForwardOffsetLimit);
			loaded.enableNeckCompensation =
				GetPrivateProfileIntA(
					"Camera",
					"EnableNeckCompensation",
					loaded.enableNeckCompensation ? 1 : 0,
					configurationPath) != 0;
			loaded.neckForwardStartPitch =
				ReadFloat(
					"Camera",
					"NeckForwardStartPitch",
					loaded.neckForwardStartPitch);
			loaded.neckForwardFullPitch =
				ReadFloat(
					"Camera",
					"NeckForwardFullPitch",
					loaded.neckForwardFullPitch);
			if (loaded.neckForwardStartPitch < -89.0f ||
				loaded.neckForwardStartPitch > 89.0f ||
				loaded.neckForwardFullPitch < -89.0f ||
				loaded.neckForwardFullPitch > 89.0f ||
				loaded.neckForwardFullPitch <=
					loaded.neckForwardStartPitch)
			{
				Log(
					"Rejected neck pitch range %.1f..%.1f; using "
					"15.0..75.0 degrees.",
					loaded.neckForwardStartPitch,
					loaded.neckForwardFullPitch);
				loaded.neckForwardStartPitch = 15.0f;
				loaded.neckForwardFullPitch = 75.0f;
			}
			loaded.neckForwardMaximum = ClampValue(
				ReadFloat(
					"Camera",
					"NeckForwardMaximum",
					loaded.neckForwardMaximum),
				0.0f,
				NeckForwardMaximumLimit);
			loaded.enablePositionSmoothing =
				GetPrivateProfileIntA(
					"Camera",
					"EnablePositionSmoothing",
					loaded.enablePositionSmoothing ? 1 : 0,
					configurationPath) != 0;
			loaded.positionSmoothingTime = ClampValue(
				ReadFloat(
					"Camera",
					"PositionSmoothingTime",
					loaded.positionSmoothingTime),
				0.001f,
				1.0f);
			loaded.headPositionInfluence = ClampValue(
				ReadFloat(
					"Camera",
					"HeadPositionInfluence",
					loaded.headPositionInfluence),
				0.0f,
				1.0f);
			loaded.maximumPositionLag = ClampValue(
				ReadFloat(
					"Camera",
					"MaximumPositionLag",
					loaded.maximumPositionLag),
				0.0f,
				50.0f);
			loaded.teleportSnapDistance = ClampValue(
				ReadFloat(
					"Camera",
					"TeleportSnapDistance",
					loaded.teleportSnapDistance),
				1.0f,
				10000.0f);
			loaded.enableHeadRotationSmoothing =
				GetPrivateProfileIntA(
					"Camera",
					"EnableHeadRotationSmoothing",
					loaded.enableHeadRotationSmoothing ? 1 : 0,
					configurationPath) != 0;
			loaded.headYawInfluence = ClampValue(
				ReadFloat(
					"Camera",
					"HeadYawInfluence",
					loaded.headYawInfluence),
				0.0f,
				1.0f);
			loaded.headPitchInfluence = ClampValue(
				ReadFloat(
					"Camera",
					"HeadPitchInfluence",
					loaded.headPitchInfluence),
				0.0f,
				1.0f);
			loaded.headRollInfluence = ClampValue(
				ReadFloat(
					"Camera",
					"HeadRollInfluence",
					loaded.headRollInfluence),
				0.0f,
				1.0f);
			loaded.rotationSmoothingTime = ClampValue(
				ReadFloat(
					"Camera",
					"RotationSmoothingTime",
					loaded.rotationSmoothingTime),
				0.001f,
				1.0f);
			loaded.keepFirstPersonWhileEating =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileEating",
					loaded.keepFirstPersonWhileEating ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileDrinking =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileDrinking",
					loaded.keepFirstPersonWhileDrinking ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileUsingPotions =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileUsingPotions",
					loaded.keepFirstPersonWhileUsingPotions ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileSmoking =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileSmoking",
					loaded.keepFirstPersonWhileSmoking ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileUsingMaps =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileUsingMaps",
					loaded.keepFirstPersonWhileUsingMaps ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileUsingContainers =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileUsingContainers",
					loaded.keepFirstPersonWhileUsingContainers ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileCooking =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileCooking",
					loaded.keepFirstPersonWhileCooking ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileSitting =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileSitting",
					loaded.keepFirstPersonWhileSitting ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileUsingWaterPipe =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileUsingWaterPipe",
					loaded.keepFirstPersonWhileUsingWaterPipe ? 1 : 0,
					configurationPath) != 0;
			loaded.keepFirstPersonWhileSleeping =
				GetPrivateProfileIntA(
					"Interactions",
					"KeepFirstPersonWhileSleeping",
					loaded.keepFirstPersonWhileSleeping ? 1 : 0,
					configurationPath) != 0;
			loaded.safeInteractionExitGraceFrames = ClampValue(
				static_cast<int>(GetPrivateProfileIntA(
					"Interactions",
					"SafeInteractionExitGraceFrames",
					loaded.safeInteractionExitGraceFrames,
					configurationPath)),
				0,
				SafeInteractionExitGraceFramesLimit);
			loaded.showPitchDebug =
				GetPrivateProfileIntA(
					"Debug",
					"ShowPitchDebug",
					loaded.showPitchDebug ? 1 : 0,
					configurationPath) != 0;
			loaded.showSmoothingDebug =
				GetPrivateProfileIntA(
					"Debug",
					"ShowSmoothingDebug",
					loaded.showSmoothingDebug ? 1 : 0,
					configurationPath) != 0;
			loaded.showRotationDebug =
				GetPrivateProfileIntA(
					"Debug",
					"ShowRotationDebug",
					loaded.showRotationDebug ? 1 : 0,
					configurationPath) != 0;
			loaded.showBodyDebug =
				GetPrivateProfileIntA(
					"Debug",
					"ShowBodyDebug",
					loaded.showBodyDebug ? 1 : 0,
					configurationPath) != 0;
			loaded.showInteractionDebug =
				GetPrivateProfileIntA(
					"Debug",
					"ShowInteractionDebug",
					loaded.showInteractionDebug ? 1 : 0,
					configurationPath) != 0;
			config = loaded;
			pitchDegrees = ClampValue(
				pitchDegrees,
				config.pitchMinimum,
				config.pitchMaximum);

			Log(
				"Configuration loaded: key=%d, mouseY=%.3f, "
				"invertY=%d, pitch=%.1f..%.1f, resetPitch=%d, "
				"horizontalFov=%.1f, applyFov=%d, showBody=%d, "
				"hideHead=%d, hideHeadAttachments=%d, "
				"heightOffset=%.3f, forwardOffset=%.3f, "
				"neckCompensation=%d/%.1f..%.1f/%.3f, "
				"positionSmoothing=%d/%.3fs, "
				"headPositionInfluence=%.3f, "
				"maximumLag=%.3f, teleportSnap=%.3f, "
				"headRotationSmoothing=%d/%.3fs, "
				"headYawInfluence=%.3f, headPitchInfluence=%.3f, "
				"headRollInfluence=%.3f, pitchDebug=%d, "
				"smoothingDebug=%d, rotationDebug=%d, bodyDebug=%d, "
				"interactionDebug=%d, safeInteractions="
				"%d/%d/%d/%d/%d/%d/%d/%d/%d/%d, "
				"safeInteractionExitGraceFrames=%d.",
				config.toggleKey,
				config.mouseSensitivityY,
				config.invertMouseY ? 1 : 0,
				config.pitchMinimum,
				config.pitchMaximum,
				config.resetPitchOnEnable ? 1 : 0,
				config.horizontalFov,
				config.applyFov ? 1 : 0,
				config.showBody ? 1 : 0,
				config.hideHead ? 1 : 0,
				config.hideHeadAttachments ? 1 : 0,
				config.cameraHeightOffset,
				config.cameraForwardOffset,
				config.enableNeckCompensation ? 1 : 0,
				config.neckForwardStartPitch,
				config.neckForwardFullPitch,
				config.neckForwardMaximum,
				config.enablePositionSmoothing ? 1 : 0,
				config.positionSmoothingTime,
				config.headPositionInfluence,
				config.maximumPositionLag,
				config.teleportSnapDistance,
				config.enableHeadRotationSmoothing ? 1 : 0,
				config.rotationSmoothingTime,
				config.headYawInfluence,
				config.headPitchInfluence,
				config.headRollInfluence,
				config.showPitchDebug ? 1 : 0,
				config.showSmoothingDebug ? 1 : 0,
				config.showRotationDebug ? 1 : 0,
				config.showBodyDebug ? 1 : 0,
				config.showInteractionDebug ? 1 : 0,
				config.keepFirstPersonWhileEating ? 1 : 0,
				config.keepFirstPersonWhileDrinking ? 1 : 0,
				config.keepFirstPersonWhileUsingPotions ? 1 : 0,
				config.keepFirstPersonWhileSmoking ? 1 : 0,
				config.keepFirstPersonWhileUsingMaps ? 1 : 0,
				config.keepFirstPersonWhileUsingContainers ? 1 : 0,
				config.keepFirstPersonWhileCooking ? 1 : 0,
				config.keepFirstPersonWhileSitting ? 1 : 0,
				config.keepFirstPersonWhileUsingWaterPipe ? 1 : 0,
				config.keepFirstPersonWhileSleeping ? 1 : 0,
				config.safeInteractionExitGraceFrames);
		}

		bool VerifyExecutable()
		{
			const auto module =
				reinterpret_cast<const unsigned char*>(GetModuleHandleA(nullptr));
			if (!IsReadable(module))
			{
				Log("Compatibility check failed: main module is unreadable.");
				return false;
			}

			const auto dos =
				reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
			if (!IsReadable(dos) ||
				dos->e_magic != IMAGE_DOS_SIGNATURE ||
				dos->e_lfanew <= 0 ||
				dos->e_lfanew >= 0x1000)
			{
				Log("Compatibility check failed: invalid DOS header.");
				return false;
			}

			const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
				module + dos->e_lfanew);
			if (!IsReadable(nt) ||
				nt->Signature != IMAGE_NT_SIGNATURE ||
				nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
				nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
			{
				Log(
					"Compatibility check failed: process is not a valid "
					"x86 PE image.");
				return false;
			}

			Log(
				"Executable fingerprint: timestamp=%08lX, "
				"imageBase=%08lX, imageSize=%08lX.",
				nt->FileHeader.TimeDateStamp,
				nt->OptionalHeader.ImageBase,
				nt->OptionalHeader.SizeOfImage);

			if (nt->FileHeader.TimeDateStamp != SupportedTimeDateStamp ||
				nt->OptionalHeader.ImageBase != SupportedImageBase ||
				nt->OptionalHeader.SizeOfImage != SupportedImageSize)
			{
				Log(
					"Compatibility check failed: expected "
					"GothicMod.exe 1.08k_mod.");
				return false;
			}

			if (GetGameVersion() != Engine_G1)
			{
				Log(
					"Compatibility check failed: Gothic API did not "
					"identify Engine_G1.");
				return false;
			}

			return true;
		}

		bool IsInsideSupportedExecutable(const void* pointer)
		{
			const auto module =
				reinterpret_cast<const unsigned char*>(GetModuleHandleA(nullptr));
			if (!module)
				return false;

			const auto dos =
				reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
			const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
				module + dos->e_lfanew);
			const auto address =
				reinterpret_cast<const unsigned char*>(pointer);
			return address >= module &&
				address < module + nt->OptionalHeader.SizeOfImage;
		}

		bool InstallDoAIHookIfReady()
		{
			if (doAIHook != nullptr)
				return true;
			if (!compatibleExecutable)
				return false;

			zCAICamera* camera = zCAICamera::GetCurrent();
			if (!IsReadable(camera))
				return false;

			void** vtable = *reinterpret_cast<void***>(camera);
			if (!IsReadableMemory(
					vtable,
					(DoAIVtableSlot + 1) * sizeof(void*)))
				return false;

			void* entry = vtable[DoAIVtableSlot];
			if (!IsInsideSupportedExecutable(entry) ||
				!IsExecutableAddress(entry))
			{
				Log(
					"Hook installation rejected: vtable slot %u entry %p "
					"is not executable code in GothicMod.exe.",
					static_cast<unsigned>(DoAIVtableSlot),
					entry);
				return false;
			}

			doAIHook = new CInvoke<DoAIHookFunction>(
				entry,
				static_cast<DoAIHookFunction>(&Hooked_zCAICamera_DoAI),
				IVK_NORMAL);
			if (!CCallBack::IsHooked(const_cast<THookInfo&>(doAIHook->GetHookInfo()))) {
				delete doAIHook;
				doAIHook = nullptr;
				Log("Post-DoAI detour installation failed in Union CInvoke.");
				return false;
			}
			hookedDoAIEntry = entry;
			Log(
				"Post-DoAI detour installed from runtime zCAICamera "
				"vtable slot %u at %p; ABI=thiscall ECX + two stack args, "
				"wrapper=fastcall ECX/EDX + two stack args.",
				static_cast<unsigned>(DoAIVtableSlot),
				entry);
			return true;
		}

		void* ResolveSupportedExecutableAddress(uintptr_t absoluteAddress)
		{
			const auto module =
				reinterpret_cast<unsigned char*>(GetModuleHandleA(nullptr));
			if (!module || absoluteAddress < SupportedImageBase)
				return nullptr;

			return module + (absoluteAddress - SupportedImageBase);
		}

		bool VerifyInteractionHookEntry(
			const char* name,
			uintptr_t absoluteAddress,
			const unsigned char* expected,
			size_t expectedSize)
		{
			const void* entry =
				ResolveSupportedExecutableAddress(absoluteAddress);
			if (!IsInsideSupportedExecutable(entry) ||
				!IsExecutableAddress(entry) ||
				!IsReadableMemory(entry, expectedSize) ||
				std::memcmp(entry, expected, expectedSize) != 0)
			{
				Log(
					"Interaction hook validation failed: %s at %p "
					"does not match the supported GothicMod.exe entry.",
					name,
					entry);
				return false;
			}

			return true;
		}

		bool InstallInteractionHook()
		{
			if (evDrinkHook != nullptr)
				return true;
			if (!compatibleExecutable || interactionHookAttempted)
				return false;
			interactionHookAttempted = true;

			const unsigned char evDrinkBytes[] =
			{
				0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x6A, 0xFF
			};

			if (!VerifyInteractionHookEntry(
					"oCNpc::EV_Drink",
					EVDrinkAddress,
					evDrinkBytes,
					sizeof(evDrinkBytes)))
			{
				Log(
					"The consumption hook remains disabled because its "
					"entry fingerprint was rejected.");
				return false;
			}

			evDrinkHook = new CInvoke<EVDrinkHookFunction>(
				ResolveSupportedExecutableAddress(EVDrinkAddress),
				static_cast<EVDrinkHookFunction>(
					&Hooked_oCNpc_EV_Drink),
				IVK_NORMAL);
			if (!CCallBack::IsHooked(const_cast<THookInfo&>(evDrinkHook->GetHookInfo()))) {
				delete evDrinkHook;
				evDrinkHook = nullptr;
				Log("Consumption detour installation failed in Union CInvoke.");
				return false;
			}

			Log(
				"Separate consumption detour installed: EV_Drink=%p "
				"(thiscall ECX + message stack; fastcall wrapper "
				"ECX/EDX + original stack argument). The camera hook "
				"is unchanged and no movement controller is hooked.",
				ResolveSupportedExecutableAddress(EVDrinkAddress));
			return true;
		}

		bool IsModelNodeCurrent(
			zCModel* model,
			zCModelNodeInst* node)
		{
			if (!IsReadable(model) || !IsReadable(node))
				return false;

			const int count = model->nodeList.GetNumInList();
			if (count <= 0 || count > 4096 ||
				!IsReadableMemory(
					model->nodeList.GetArray(),
					sizeof(zCModelNodeInst*) *
						static_cast<size_t>(count)))
				return false;

			for (int index = 0; index < count; ++index)
			{
				if (model->nodeList[index] == node)
					return true;
			}
			return false;
		}

		bool IsAttachmentListReadable(zCModel* model)
		{
			if (!IsReadable(model))
				return false;

			const int count = model->attachedVobList.GetNumInList();
			return count >= 0 &&
				count <= 1024 &&
				(count == 0 ||
					IsReadableMemory(
						model->attachedVobList.GetArray(),
						sizeof(zCModel::zTMdl_NodeVobAttachment) *
							static_cast<size_t>(count)));
		}

		bool IsNodeAtOrBelow(
			zCModelNodeInst* candidate,
			zCModelNodeInst* ancestor)
		{
			for (int depth = 0;
				candidate != nullptr && depth < 128;
				++depth)
			{
				if (candidate == ancestor)
					return true;
				if (!IsReadable(candidate))
					return false;
				candidate = candidate->parentNode;
			}
			return false;
		}

		bool IsHeadAttachmentNode(zCModelNodeInst* node)
		{
			return node != nullptr &&
				(IsNodeAtOrBelow(node, visualHeadNode) ||
					node == visualHelmetNode ||
					node == visualJawsNode);
		}

		zCModel::zTMdl_NodeVobAttachment* FindCurrentAttachment(
			zCModel* model,
			zCVob* vob)
		{
			if (!IsAttachmentListReadable(model))
				return nullptr;

			const int count = model->attachedVobList.GetNumInList();
			for (int index = 0; index < count; ++index)
			{
				zCModel::zTMdl_NodeVobAttachment& attachment =
					model->attachedVobList[index];
				if (attachment.vob == vob)
					return &attachment;
			}
			return nullptr;
		}

		int FindHiddenAttachment(zCVob* vob)
		{
			for (size_t index = 0;
				index < hiddenHeadAttachments.size();
				++index)
			{
				if (hiddenHeadAttachments[index].vob == vob)
					return static_cast<int>(index);
			}
			return -1;
		}

		void ReleaseOriginalHeadVisual()
		{
			zCVisual* visual = originalHeadVisual;
			originalHeadVisual = nullptr;
			headVisualResolved = false;
			if (IsReadable(visual))
				visual->Release();
		}

		void ReleaseVisualModel()
		{
			zCModel* model = visualModel;
			visualModel = nullptr;
			if (IsReadable(model))
				model->Release();
		}

		void ReleaseVisualOwner()
		{
			oCNpc* owner = visualOwner;
			if (!visualOwnerRetained)
				return;
			visualOwnerRetained = false;
			if (IsReadable(owner))
				owner->Release();
		}

		BodyDebugSnapshot CaptureBodyDebugSnapshot()
		{
			BodyDebugSnapshot snapshot;
			snapshot.initialized = true;
			snapshot.owner = visualOwner;
			snapshot.model = visualModel;
			snapshot.headNode = visualHeadNode;
			snapshot.originalHeadVisual = originalHeadVisual;
			snapshot.headVisualResolved = headVisualResolved;
			snapshot.headHiddenByPlugin = headHiddenByPlugin;
			snapshot.fullBodyHiddenByPlugin =
				fullBodyHiddenByPlugin;

			if (IsReadable(visualOwner))
			{
				snapshot.bodyState =
					visualOwner->GetBodyState() & BS_ONLY_STATE;
				snapshot.playerVisible =
					visualOwner->showVisual != 0;
				snapshot.visualAlphaEnabled =
					visualOwner->visualAlphaEnabled != 0;
				snapshot.visualAlpha =
					visualOwner->visualAlpha;
				snapshot.idle =
					snapshot.bodyState == BS_STAND;
			}

			if (IsReadable(visualModel) &&
				IsModelNodeCurrent(visualModel, visualHeadNode))
				snapshot.currentHeadVisual =
					visualHeadNode->nodeVisual;

			return snapshot;
		}

		bool BodyDebugSnapshotChanged(
			const BodyDebugSnapshot& current)
		{
			if (!bodyDebugSnapshot.initialized)
				return true;

			return
				current.bodyState != bodyDebugSnapshot.bodyState ||
				current.owner != bodyDebugSnapshot.owner ||
				current.model != bodyDebugSnapshot.model ||
				current.headNode != bodyDebugSnapshot.headNode ||
				current.currentHeadVisual !=
					bodyDebugSnapshot.currentHeadVisual ||
				current.originalHeadVisual !=
					bodyDebugSnapshot.originalHeadVisual ||
				current.headVisualResolved !=
					bodyDebugSnapshot.headVisualResolved ||
				current.headHiddenByPlugin !=
					bodyDebugSnapshot.headHiddenByPlugin ||
				current.fullBodyHiddenByPlugin !=
					bodyDebugSnapshot.fullBodyHiddenByPlugin ||
				current.playerVisible !=
					bodyDebugSnapshot.playerVisible ||
				current.visualAlphaEnabled !=
					bodyDebugSnapshot.visualAlphaEnabled ||
				std::fabs(
					current.visualAlpha -
					bodyDebugSnapshot.visualAlpha) > 0.0001f ||
				current.idle != bodyDebugSnapshot.idle;
		}

		void LogBodyDebugState(
			const char* reason,
			bool force = false)
		{
			if (!config.showBodyDebug)
				return;

			const BodyDebugSnapshot current =
				CaptureBodyDebugSnapshot();
			if (!force && !BodyDebugSnapshotChanged(current))
				return;

			const char* idleTransition = "unchanged";
			if (!bodyDebugSnapshot.initialized)
				idleTransition = current.idle ? "entered" : "outside";
			else if (!bodyDebugSnapshot.idle && current.idle)
				idleTransition = "entered";
			else if (bodyDebugSnapshot.idle && !current.idle)
				idleTransition = "exited";

			Log(
				"BODY_DEBUG reason=%s bodyState=%d idle=%d/%s "
				"player=%p model=%p headNode=%p nodeVisual=%p "
				"originalHeadVisual=%p headVisualResolved=%d "
				"headHiddenByPlugin=%d fullBodyHiddenByPlugin=%d "
				"playerVisible=%d alphaEnabled=%d alpha=%.3f.",
				reason,
				current.bodyState,
				current.idle ? 1 : 0,
				idleTransition,
				current.owner,
				current.model,
				current.headNode,
				current.currentHeadVisual,
				current.originalHeadVisual,
				current.headVisualResolved ? 1 : 0,
				current.headHiddenByPlugin ? 1 : 0,
				current.fullBodyHiddenByPlugin ? 1 : 0,
				current.playerVisible ? 1 : 0,
				current.visualAlphaEnabled ? 1 : 0,
				current.visualAlpha);
			bodyDebugSnapshot = current;
		}

		bool EnsureSelectiveBodyVisible(
			const char* reason,
			bool nativeFadeCandidate)
		{
			if (playerVisualMode != PlayerVisualMode::SelectiveHead ||
				!config.showBody ||
				!IsReadable(visualOwner))
				return false;

			const bool wasVisible = visualOwner->showVisual != 0;
			const bool wasAlphaEnabled =
				visualOwner->visualAlphaEnabled != 0;
			const float previousAlpha = visualOwner->visualAlpha;
			const bool correctionNeeded =
				!wasVisible ||
				wasAlphaEnabled ||
				!std::isfinite(previousAlpha) ||
				std::fabs(previousAlpha - 1.0f) > 0.0001f;

			if (correctionNeeded)
			{
				visualOwner->showVisual = 1;
				visualOwner->visualAlphaEnabled = 0;
				visualOwner->visualAlpha = 1.0f;

				if (!nativeFadeCandidate ||
					!nativeBodyFadeCorrectionActive)
				LogBodyDebugState(reason, true);
				if (nativeFadeCandidate)
					nativeBodyFadeCorrectionActive = true;
			}
			else if (nativeFadeCandidate &&
				nativeBodyFadeCorrectionActive)
			{
				nativeBodyFadeCorrectionActive = false;
				LogBodyDebugState(
					"native target fade no longer detected",
					true);
			}

			return correctionNeeded;
		}

		void RestoreSelectiveBodyState()
		{
			if (selectiveBodyStateCaptured &&
				IsReadable(visualOwner))
			{
				visualOwner->showVisual =
					originalBodyVisibility ? 1 : 0;
				visualOwner->visualAlphaEnabled =
					originalBodyAlphaEnabled ? 1 : 0;
				visualOwner->visualAlpha = originalBodyAlpha;
			}
			selectiveBodyStateCaptured = false;
			nativeBodyFadeCorrectionActive = false;
		}

		int RestoreTrackedAttachments()
		{
			int restored = 0;
			for (HiddenHeadAttachment& hidden :
				hiddenHeadAttachments)
			{
				zCVob* vob = hidden.vob;
				hidden.vob = nullptr;
				if (!IsReadable(vob))
					continue;

				vob->showVisual = hidden.originalVisibility ? 1 : 0;
				vob->Release();
				++restored;
			}
			hiddenHeadAttachments.clear();
			return restored;
		}

		void ClearPlayerVisualState()
		{
			playerVisualMode = PlayerVisualMode::NoneValue;
			visualOwner = nullptr;
			visualModel = nullptr;
			visualHeadNode = nullptr;
			visualHelmetNode = nullptr;
			visualJawsNode = nullptr;
			visualOwnerRetained = false;
			originalHeadVisual = nullptr;
			headVisualResolved = false;
			headHiddenByPlugin = false;
			fullBodyHiddenByPlugin = false;
			selectiveBodyStateCaptured = false;
			nativeBodyFadeCorrectionActive = false;
			hiddenHeadAttachments.clear();
			bodyDebugSnapshot = BodyDebugSnapshot();
		}

		void RestorePlayerVisuals()
		{
			if (playerVisualMode == PlayerVisualMode::NoneValue)
				return;

			if (playerVisualMode == PlayerVisualMode::EntireBody)
			{
				if (IsReadable(visualOwner))
					visualOwner->showVisual =
						originalBodyVisibility ? 1 : 0;
				fullBodyHiddenByPlugin = false;
				Log(
					"ACTION body restore: player=%p visibility=%d.",
					visualOwner,
					originalBodyVisibility ? 1 : 0);
				LogBodyDebugState("full body restored", true);
				ReleaseVisualOwner();
				ClearPlayerVisualState();
				return;
			}

			const int restoredAttachments = RestoreTrackedAttachments();
			bool restoredHead = false;

			if (headHiddenByPlugin &&
				headVisualResolved &&
				IsReadable(visualModel) &&
				IsModelNodeCurrent(visualModel, visualHeadNode) &&
				IsReadable(originalHeadVisual))
			{
				if (visualHeadNode->nodeVisual == nullptr)
					visualModel->SetNodeVisual(
						visualHeadNode,
						originalHeadVisual,
						0);

				restoredHead =
					visualHeadNode->nodeVisual ==
						originalHeadVisual;
			}

			headHiddenByPlugin = false;
			RestoreSelectiveBodyState();
			Log(
				"ACTION selective restore: player=%p model=%p "
				"head=%d attachments=%d.",
				visualOwner,
				visualModel,
				restoredHead ? 1 : 0,
				restoredAttachments);
			LogBodyDebugState("selective state restored", true);
			ReleaseOriginalHeadVisual();
			ReleaseVisualModel();
			ReleaseVisualOwner();
			ClearPlayerVisualState();
		}

		void CacheHeadAttachmentNodes(zCModel* model)
		{
			zSTRING helmetName("ZS_HELMET");
			zSTRING jawsName("ZS_JAWS");
			visualHelmetNode = model->SearchNode(helmetName);
			visualJawsNode = model->SearchNode(jawsName);
		}

		int HideNewHeadAttachments()
		{
			if (!config.hideHeadAttachments ||
				!IsAttachmentListReadable(visualModel))
				return 0;

			int hiddenCount = 0;
			const int count =
				visualModel->attachedVobList.GetNumInList();
			for (int index = 0; index < count; ++index)
			{
				zCModel::zTMdl_NodeVobAttachment& attachment =
					visualModel->attachedVobList[index];
				if (!IsHeadAttachmentNode(attachment.mnode) ||
					!IsReadable(attachment.vob) ||
					FindHiddenAttachment(attachment.vob) >= 0)
					continue;

				HiddenHeadAttachment hidden;
				hidden.vob = attachment.vob;
				hidden.originalVisibility =
					attachment.vob->showVisual != 0;
				hiddenHeadAttachments.push_back(hidden);
				hidden.vob->AddRef();
				attachment.vob->showVisual = 0;
				++hiddenCount;
			}
			return hiddenCount;
		}

		void ApplyPlayerVisuals(
			oCNpc* owner,
			zCModel* model,
			zCModelNodeInst* headNode)
		{
			visualOwner = owner;
			if (!config.showBody)
			{
				visualOwner->AddRef();
				visualOwnerRetained = true;
				originalBodyVisibility = owner->showVisual != 0;
				owner->showVisual = 0;
				playerVisualMode = PlayerVisualMode::EntireBody;
				fullBodyHiddenByPlugin = true;
				Log(
					"ACTION body hide: player=%p "
					"originalVisibility=%d.",
					owner,
					originalBodyVisibility ? 1 : 0);
				LogBodyDebugState(
					"ShowBody=0 full body hide",
					true);
				return;
			}

			playerVisualMode = PlayerVisualMode::SelectiveHead;
			visualOwner->AddRef();
			visualOwnerRetained = true;
			visualModel = model;
			visualModel->AddRef();
			visualHeadNode = headNode;
			CacheHeadAttachmentNodes(model);

			originalBodyVisibility = owner->showVisual != 0;
			originalBodyAlphaEnabled =
				owner->visualAlphaEnabled != 0;
			originalBodyAlpha = owner->visualAlpha;
			selectiveBodyStateCaptured = true;
			fullBodyHiddenByPlugin = false;
			EnsureSelectiveBodyVisible(
				"selective body visibility initialized",
				false);

			if (config.hideHead &&
				IsReadable(headNode->nodeVisual))
			{
				originalHeadVisual = headNode->nodeVisual;
				originalHeadVisual->AddRef();
				headVisualResolved = true;
				model->SetNodeVisual(headNode, nullptr, 0);
				headHiddenByPlugin =
					headNode->nodeVisual == nullptr;
			}
			else
			{
				headVisualResolved = false;
				headHiddenByPlugin = false;
				if (config.hideHead)
				Log(
					"Selective head visual unresolved: player=%p "
					"model=%p headNode=%p nodeVisual=%p; body "
					"remains visible and no full-body fallback "
					"is permitted.",
					owner,
					model,
					headNode,
					headNode->nodeVisual);
			}

			const int hiddenAttachments = HideNewHeadAttachments();
			Log(
				"ACTION selective hide: player=%p model=%p "
				"headNode=%p originalHeadVisual=%p "
				"headResolved=%d headHidden=%d attachments=%d.",
				owner,
				model,
				headNode,
				originalHeadVisual,
				headVisualResolved ? 1 : 0,
				headHiddenByPlugin ? 1 : 0,
				hiddenAttachments);
			LogBodyDebugState("selective hide applied", true);
		}

		void ReconcileSelectivePlayerVisuals(
			zCModel* model,
			zCModelNodeInst* headNode)
		{
			if (playerVisualMode != PlayerVisualMode::SelectiveHead)
				return;

			if (model != visualModel || headNode != visualHeadNode)
			{
				const int restoredAttachments =
					RestoreTrackedAttachments();
				bool restoredHead = false;
				if (headHiddenByPlugin &&
					headVisualResolved &&
					IsReadable(visualModel) &&
					IsModelNodeCurrent(visualModel, visualHeadNode) &&
					IsReadable(originalHeadVisual))
				{
					if (visualHeadNode->nodeVisual == nullptr)
						visualModel->SetNodeVisual(
							visualHeadNode,
							originalHeadVisual,
							0);
					restoredHead =
						visualHeadNode->nodeVisual ==
							originalHeadVisual;
				}
				headHiddenByPlugin = false;
				RestoreSelectiveBodyState();
				Log(
					"ACTION selective model refresh: oldModel=%p "
					"newModel=%p oldHead=%p newHead=%p "
					"restoredHead=%d restoredAttachments=%d.",
					visualModel,
					model,
					visualHeadNode,
					headNode,
					restoredHead ? 1 : 0,
					restoredAttachments);
				LogBodyDebugState(
					"model or head node recreated",
					true);
				ReleaseOriginalHeadVisual();
				ReleaseVisualModel();
				ReleaseVisualOwner();
				ClearPlayerVisualState();
				ApplyPlayerVisuals(activePlayer, model, headNode);
				return;
			}

			bool headRefreshed = false;
			if (config.hideHead &&
				IsReadable(headNode->nodeVisual))
			{
				zCVisual* replacement = headNode->nodeVisual;
				if (replacement != originalHeadVisual)
				{
					replacement->AddRef();
					zCVisual* previous = originalHeadVisual;
					originalHeadVisual = replacement;
					if (IsReadable(previous))
						previous->Release();
				}
				headVisualResolved = true;
				model->SetNodeVisual(headNode, nullptr, 0);
				headHiddenByPlugin =
					headNode->nodeVisual == nullptr;
				headRefreshed = headHiddenByPlugin;
			}
			else if (config.hideHead &&
				headNode->nodeVisual == nullptr &&
				headVisualResolved &&
				IsReadable(originalHeadVisual) &&
				headHiddenByPlugin)
			{
				// Explicit expected state: nullptr means the plugin has
				// successfully hidden the retained original head visual.
			}
			else if (config.hideHead)
			{
				headVisualResolved = false;
				headHiddenByPlugin = false;
			}

			int restoredAttachments = 0;
			for (size_t index = 0;
				index < hiddenHeadAttachments.size();)
			{
				HiddenHeadAttachment& hidden =
					hiddenHeadAttachments[index];
				zCModel::zTMdl_NodeVobAttachment* attachment =
					FindCurrentAttachment(model, hidden.vob);
				if (!attachment)
				{
					zCVob* vob = hidden.vob;
					hidden.vob = nullptr;
					if (IsReadable(vob))
					{
						vob->showVisual =
							hidden.originalVisibility ? 1 : 0;
						vob->Release();
						++restoredAttachments;
					}
					hiddenHeadAttachments.erase(
						hiddenHeadAttachments.begin() + index);
					continue;
				}
				if (!IsHeadAttachmentNode(attachment->mnode))
				{
					if (IsReadable(attachment->vob))
					{
						attachment->vob->showVisual =
							hidden.originalVisibility ? 1 : 0;
						attachment->vob->Release();
						hidden.vob = nullptr;
						++restoredAttachments;
					}
					hiddenHeadAttachments.erase(
						hiddenHeadAttachments.begin() + index);
					continue;
				}
				if (IsReadable(attachment->vob) &&
					attachment->vob->showVisual != 0)
					attachment->vob->showVisual = 0;
				++index;
			}

			const int hiddenAttachments = HideNewHeadAttachments();
			EnsureSelectiveBodyVisible(
				"game-loop selective body check",
				false);
			if (headRefreshed ||
				hiddenAttachments != 0 ||
				restoredAttachments != 0)
			{
				Log(
					"ACTION selective transition: model=%p "
					"headRefreshed=%d hiddenAttachments=%d "
					"restoredAttachments=%d.",
					model,
					headRefreshed ? 1 : 0,
					hiddenAttachments,
					restoredAttachments);
				LogBodyDebugState(
					headRefreshed
						? "head visual recreated and hidden"
						: "head attachment state changed",
					true);
			}
			else
			{
				LogBodyDebugState(
					"body state or idle transition",
					false);
			}
		}

		bool ReadActiveFov(float& horizontal, float& vertical)
		{
			if (!IsReadable(ogame) ||
				!IsReadable(activeRenderCamera) ||
				ogame->camera != activeRenderCamera)
				return false;

			activeRenderCamera->GetFOV(horizontal, vertical);
			return std::isfinite(horizontal) &&
				std::isfinite(vertical);
		}

		bool IsTargetFov(float horizontal, float vertical)
		{
			return std::fabs(horizontal - targetFovH) <=
					FovToleranceDegrees &&
				std::fabs(vertical - targetFovV) <=
					FovToleranceDegrees;
		}

		void CaptureAndApplyFov()
		{
			activeRenderCamera =
				IsReadable(ogame) ? ogame->camera : nullptr;
			if (!IsReadable(activeRenderCamera))
			{
				activeRenderCamera = nullptr;
				return;
			}

			if (!config.applyFov)
			{
				Log(
					"ACTION FOV disabled: gameCamera=%p activeCam=%p.",
					activeRenderCamera,
					zCCamera::activeCam);
				return;
			}

			activeRenderCamera->GetFOV(originalFovH, originalFovV);
			haveOriginalFov =
				std::isfinite(originalFovH) &&
				std::isfinite(originalFovV);
			if (!haveOriginalFov)
			{
				Log(
					"ACTION FOV rejected: camera=%p returned "
					"non-finite original values.",
					activeRenderCamera);
				return;
			}

			const float width =
				activeRenderCamera->vpData.xdimFloat;
			const float height =
				activeRenderCamera->vpData.ydimFloat;
			targetAspect =
				width > 0.0f && height > 0.0f
					? width / height
					: 4.0f / 3.0f;
			targetFovH = config.horizontalFov;
			const float horizontalRadians =
				targetFovH * DegreesToRadians;
			targetFovV =
				2.0f *
				std::atan(
					std::tan(horizontalRadians * 0.5f) /
					targetAspect) *
				RadiansToDegrees;

			activeRenderCamera->SetFOV(targetFovH, targetFovV);
			float appliedH = 0.0f;
			float appliedV = 0.0f;
			activeRenderCamera->GetFOV(appliedH, appliedV);
			fovCorrectionCount = 0;
			fovCorrectionLogsWritten = 0;
			Log(
				"ACTION FOV apply: gameCamera=%p activeCam=%p "
				"connectedVob=%p viewport=%.0fx%.0f aspect=%.6f "
				"original=%.3f/%.3f requested=%.3f/%.3f "
				"readback=%.3f/%.3f degrees.",
				activeRenderCamera,
				zCCamera::activeCam,
				activeRenderCamera->connectedVob,
				width,
				height,
				targetAspect,
				originalFovH,
				originalFovV,
				targetFovH,
				targetFovV,
				appliedH,
				appliedV);
		}

		void EnsureTargetFov(const char* phase)
		{
			if (!config.applyFov || !haveOriginalFov)
				return;

			float beforeH = 0.0f;
			float beforeV = 0.0f;
			if (!ReadActiveFov(beforeH, beforeV) ||
				IsTargetFov(beforeH, beforeV))
				return;

			++fovCorrectionCount;
			activeRenderCamera->SetFOV(targetFovH, targetFovV);
			float afterH = 0.0f;
			float afterV = 0.0f;
			activeRenderCamera->GetFOV(afterH, afterV);

			if (config.showPitchDebug ||
				fovCorrectionLogsWritten < FovCorrectionLogLimit)
			{
				Log(
					"FOV overwrite corrected: phase=%s camera=%p "
					"activeCam=%p before=%.3f/%.3f "
					"requested=%.3f/%.3f after=%.3f/%.3f "
					"aspect=%.6f correction=%d.",
					phase,
					activeRenderCamera,
					zCCamera::activeCam,
					beforeH,
					beforeV,
					targetFovH,
					targetFovV,
					afterH,
					afterV,
					targetAspect,
					fovCorrectionCount);
				++fovCorrectionLogsWritten;
				if (!config.showPitchDebug &&
					fovCorrectionLogsWritten ==
						FovCorrectionLogLimit)
				{
					Log(
						"FOV overwrite log limit reached; "
						"corrections continue only when effective "
						"FOV diverges.");
				}
			}
		}

		void RestoreFov()
		{
			if (haveOriginalFov &&
				IsReadable(ogame) &&
				IsReadable(activeRenderCamera) &&
				ogame->camera == activeRenderCamera)
			{
				float beforeH = 0.0f;
				float beforeV = 0.0f;
				activeRenderCamera->GetFOV(beforeH, beforeV);
				activeRenderCamera->SetFOV(originalFovH, originalFovV);
				float restoredH = 0.0f;
				float restoredV = 0.0f;
				activeRenderCamera->GetFOV(restoredH, restoredV);
				Log(
					"ACTION FOV restore: camera=%p "
					"before=%.3f/%.3f original=%.3f/%.3f "
					"readback=%.3f/%.3f corrections=%d degrees.",
					activeRenderCamera,
					beforeH,
					beforeV,
					originalFovH,
					originalFovV,
					restoredH,
					restoredV,
					fovCorrectionCount);
			}

			haveOriginalFov = false;
			activeRenderCamera = nullptr;
			targetFovH = 0.0f;
			targetFovV = 0.0f;
			targetAspect = 0.0f;
			fovCorrectionCount = 0;
			fovCorrectionLogsWritten = 0;
		}

		void ResetHeadRotationSmoothing(const char* reason)
		{
			headRotationSmoothingInitialized = false;
			smoothedHeadYawRadians = 0.0f;
			smoothedHeadPitchRadians = 0.0f;
			smoothedHeadRollRadians = 0.0f;
			pendingRotationResetReason = reason;
			rotationDebugFrames = 0;
			rotationDebugSnapshot = RotationDebugSnapshot();
		}

		void ResetPositionSmoothing(const char* reason)
		{
			positionSmoothingInitialized = false;
			smoothedHeadOffset = zVEC3();
			previousPlayerPosition = zVEC3();
			previousHeadPosition = zVEC3();
			smoothedPositionOwner = nullptr;
			smoothedPositionModel = nullptr;
			smoothedPositionHeadNode = nullptr;
			pendingPositionResetReason = reason;
			smoothingDebugFrames = 0;
			positionDebugSnapshot = PositionDebugSnapshot();
			lastHorizontalForwardValid = false;
			lastHorizontalForward = zVEC3();
			ResetHeadRotationSmoothing(reason);
		}

		ConsumptionKind ClassifyConsumptionItem(const oCItem* item)
		{
			if (!IsReadable(item))
				return ConsumptionKind::NoneValue;
			if ((item->mainflag & ITM_CAT_POTION) != 0)
				return ConsumptionKind::Potion;
			if ((item->flags & ITM_FLAG_DRINK) != 0)
				return ConsumptionKind::Drinking;
			if ((item->flags & ITM_FLAG_EAT) != 0 ||
				(item->mainflag & ITM_CAT_FOOD) != 0)
				return ConsumptionKind::Eating;
			return ConsumptionKind::Other;
		}

		void TrackConsumptionMessage(
			oCNpc* owner,
			oCMsgUseItem* message)
		{
			if (!IsReadable(owner) || !IsReadable(message))
				return;

			oCItem* item = nullptr;
			if (IsReadable(message->vob))
				item = zDYNAMIC_CAST<oCItem>(message->vob);

			if (IsReadable(item))
			{
				consumptionTracker.owner = owner;
				consumptionTracker.item = item;
				consumptionTracker.kind =
					ClassifyConsumptionItem(item);
				consumptionTracker.instance = item->instanz;
				consumptionTracker.mainFlag = item->mainflag;
				consumptionTracker.flags = item->flags;
				const zSTRING itemName = item->GetInstanceName();
				strncpy_s(
					consumptionTracker.name,
					itemName.ToChar(),
					_TRUNCATE);
			}
			else if (consumptionTracker.owner != owner)
			{
				consumptionTracker = ConsumptionTracker();
				consumptionTracker.owner = owner;
			}

			consumptionTracker.messageState = message->state;
			consumptionTracker.lastSeen = GetTickCount64();
		}

		ConsumptionKind ResolveConsumption(
			oCNpc* owner,
			int bodyState,
			oCItem*& item)
		{
			item = nullptr;
			if (!IsReadable(owner))
				return ConsumptionKind::NoneValue;

			if (bodyState == BS_ITEMINTERACT &&
				IsReadable(owner->interactItem))
			{
				item = owner->interactItem;
				return ClassifyConsumptionItem(item);
			}

			const ULONGLONG now = GetTickCount64();
			if (consumptionTracker.owner == owner &&
				consumptionTracker.kind != ConsumptionKind::NoneValue &&
				now >= consumptionTracker.lastSeen &&
				now - consumptionTracker.lastSeen <=
					ConsumptionTrackerGraceMilliseconds)
			{
				return consumptionTracker.kind;
			}

			return ConsumptionKind::NoneValue;
		}

		void CollectActiveAnimationNames(
			oCNpc* owner,
			char* destination,
			size_t capacity)
		{
			if (!destination || capacity == 0)
				return;
			destination[0] = '\0';
			if (!IsReadable(owner))
				return;

			zCModel* model = owner->GetModel();
			if (!IsReadable(model))
				return;

			const int count = ClampValue(model->numActiveAnis, 0, 6);
			for (int index = 0; index < count; ++index)
			{
				zCModelAniActive* active = model->aniChannels[index];
				if (!IsReadable(active) ||
					!IsReadable(active->protoAni))
					continue;

				const char* name =
					active->protoAni->GetAniName().ToChar();
				if (!name || name[0] == '\0')
					continue;

				if (destination[0] != '\0')
					strncat_s(destination, capacity, "|", _TRUNCATE);
				strncat_s(destination, capacity, name, _TRUNCATE);
			}

			if (destination[0] == '\0')
				strncpy_s(destination, capacity, "none", _TRUNCATE);
		}

		bool ContainsCaseInsensitive(
			const char* text,
			const char* token)
		{
			if (!text || !token || token[0] == '\0')
				return false;

			const size_t tokenLength = std::strlen(token);
			for (const char* cursor = text;
				*cursor != '\0';
				++cursor)
			{
				if (_strnicmp(cursor, token, tokenLength) == 0)
					return true;
			}
			return false;
		}

		bool EqualsCaseInsensitive(const char* left, const char* right)
		{
			return left && right && _stricmp(left, right) == 0;
		}

		const char* GetSafeInteractionTypeText(SafeInteractionType type)
		{
			switch (type)
			{
			case SafeInteractionType::Pickup:
				return "pickup";
			case SafeInteractionType::Food:
				return "food";
			case SafeInteractionType::Drink:
				return "drink";
			case SafeInteractionType::Potion:
				return "potion";
			case SafeInteractionType::Smoking:
				return "smoking";
			case SafeInteractionType::Map:
				return "map";
			case SafeInteractionType::Container:
				return "container";
			case SafeInteractionType::Cooking:
				return "cooking";
			case SafeInteractionType::Sitting:
				return "sitting";
			case SafeInteractionType::WaterPipe:
				return "water-pipe";
			case SafeInteractionType::Sleeping:
				return "sleeping";
			default:
				return "none";
			}
		}

		SafeInteractionType ToSafeInteractionType(ConsumptionKind kind)
		{
			switch (kind)
			{
			case ConsumptionKind::Eating:
				return SafeInteractionType::Food;
			case ConsumptionKind::Drinking:
				return SafeInteractionType::Drink;
			case ConsumptionKind::Potion:
				return SafeInteractionType::Potion;
			default:
				return SafeInteractionType::NoneValue;
			}
		}

		bool IsSafeInteractionEnabled(SafeInteractionType type)
		{
			switch (type)
			{
			case SafeInteractionType::Pickup:
				return true;
			case SafeInteractionType::Food:
				return config.keepFirstPersonWhileEating;
			case SafeInteractionType::Drink:
				return config.keepFirstPersonWhileDrinking;
			case SafeInteractionType::Potion:
				return config.keepFirstPersonWhileUsingPotions;
			case SafeInteractionType::Smoking:
				return config.keepFirstPersonWhileSmoking;
			case SafeInteractionType::Map:
				return config.keepFirstPersonWhileUsingMaps;
			case SafeInteractionType::Container:
				return config.keepFirstPersonWhileUsingContainers;
			case SafeInteractionType::Cooking:
				return config.keepFirstPersonWhileCooking;
			case SafeInteractionType::Sitting:
				return config.keepFirstPersonWhileSitting;
			case SafeInteractionType::WaterPipe:
				return config.keepFirstPersonWhileUsingWaterPipe;
			case SafeInteractionType::Sleeping:
				return config.keepFirstPersonWhileSleeping;
			default:
				return false;
			}
		}

		bool AllowsOpenInventory(SafeInteractionType type)
		{
			return type == SafeInteractionType::Food ||
				type == SafeInteractionType::Drink ||
				type == SafeInteractionType::Potion ||
				type == SafeInteractionType::Smoking ||
				type == SafeInteractionType::Map ||
				type == SafeInteractionType::Container;
		}

		bool IsKnownMapInstance(oCItem* item)
		{
			if (!IsReadable(item) ||
				(item->mainflag & ITM_CAT_DOCS) == 0)
				return false;

			const zSTRING instance = item->GetInstanceName();
			const char* name = instance.ToChar();
			const char* knownMaps[] =
			{
				"ItWrWorldMap",
				"ItWrWorldMap_Orc",
				"ItWrOCMap",
				"ItWrNCMap",
				"ItWrPSIMap",
				"ItWrTempleMap",
				"ItWrFociMap",
				"ItWrFocusMapPsi",
				"ItWrOMMap"
			};
			for (const char* knownMap : knownMaps)
			{
				if (EqualsCaseInsensitive(name, knownMap))
					return true;
			}
			return false;
		}

		SafeInteractionType ClassifySafeItem(oCItem* item)
		{
			const SafeInteractionType consumption =
				ToSafeInteractionType(ClassifyConsumptionItem(item));
			if (consumption != SafeInteractionType::NoneValue)
				return consumption;
			if (!IsReadable(item))
				return SafeInteractionType::NoneValue;

			const zSTRING scheme = item->GetSchemeName();
			if (EqualsCaseInsensitive(scheme.ToChar(), "JOINT"))
				return SafeInteractionType::Smoking;
			if (IsKnownMapInstance(item))
				return SafeInteractionType::Map;
			return SafeInteractionType::NoneValue;
		}

		SafeInteractionType ClassifySafeMob(
			oCMobInter* mob,
			oCMobContainer*& container)
		{
			container = nullptr;
			if (!IsReadable(mob))
				return SafeInteractionType::NoneValue;

			container = zDYNAMIC_CAST<oCMobContainer>(mob);
			if (IsReadable(container))
				return SafeInteractionType::Container;

			const zSTRING scheme = mob->GetScemeName();
			const char* name = scheme.ToChar();
			if (EqualsCaseInsensitive(name, "SMOKE"))
				return SafeInteractionType::WaterPipe;
			if (EqualsCaseInsensitive(name, "CAULDRON") ||
				EqualsCaseInsensitive(name, "PAN"))
				return SafeInteractionType::Cooking;
			if (zDYNAMIC_CAST<oCMobBed>(mob) ||
				EqualsCaseInsensitive(name, "BED") ||
				EqualsCaseInsensitive(name, "BEDHIGH") ||
				EqualsCaseInsensitive(name, "BEDLOW") ||
				EqualsCaseInsensitive(name, "LOVEBED"))
				return SafeInteractionType::Sleeping;
			if (EqualsCaseInsensitive(name, "BENCH") ||
				EqualsCaseInsensitive(name, "CHAIR") ||
				EqualsCaseInsensitive(name, "GROUND") ||
				EqualsCaseInsensitive(name, "THRONE"))
				return SafeInteractionType::Sitting;
			return SafeInteractionType::NoneValue;
		}

		bool HasSafeInteractionAnimation(
			SafeInteractionType type,
			const char* activeAnimations)
		{
			switch (type)
			{
			case SafeInteractionType::Pickup:
				return ContainsCaseInsensitive(activeAnimations, "IGET") ||
					ContainsCaseInsensitive(activeAnimations, "OGET");
			case SafeInteractionType::Food:
				return ContainsCaseInsensitive(activeAnimations, "EAT") ||
					ContainsCaseInsensitive(activeAnimations, "FOOD") ||
					ContainsCaseInsensitive(activeAnimations, "MEAT") ||
					ContainsCaseInsensitive(activeAnimations, "RICE");
			case SafeInteractionType::Drink:
				return ContainsCaseInsensitive(activeAnimations, "DRINK");
			case SafeInteractionType::Potion:
				return ContainsCaseInsensitive(activeAnimations, "POTION") ||
					ContainsCaseInsensitive(activeAnimations, "DRINK");
			case SafeInteractionType::Smoking:
				return ContainsCaseInsensitive(activeAnimations, "JOINT");
			case SafeInteractionType::Map:
				return ContainsCaseInsensitive(activeAnimations, "MAP");
			case SafeInteractionType::Container:
				return ContainsCaseInsensitive(activeAnimations, "CHEST") ||
					ContainsCaseInsensitive(activeAnimations, "CONTAINER");
			case SafeInteractionType::Cooking:
				return ContainsCaseInsensitive(activeAnimations, "COOK") ||
					ContainsCaseInsensitive(activeAnimations, "CAULDRON") ||
					ContainsCaseInsensitive(activeAnimations, "PAN");
			case SafeInteractionType::Sitting:
				return ContainsCaseInsensitive(activeAnimations, "BENCH") ||
					ContainsCaseInsensitive(activeAnimations, "CHAIR") ||
					ContainsCaseInsensitive(activeAnimations, "THRONE") ||
					ContainsCaseInsensitive(activeAnimations, "SIT");
			case SafeInteractionType::WaterPipe:
				return ContainsCaseInsensitive(activeAnimations, "SMOKE");
			case SafeInteractionType::Sleeping:
				return ContainsCaseInsensitive(activeAnimations, "BED") ||
					ContainsCaseInsensitive(activeAnimations, "LIE") ||
					ContainsCaseInsensitive(activeAnimations, "SLEEP");
			default:
				return false;
			}
		}

		bool IsExpectedInteractionBodyState(
			SafeInteractionType type,
			int bodyState)
		{
			switch (type)
			{
			case SafeInteractionType::Pickup:
				return bodyState == BS_TAKEITEM;
			case SafeInteractionType::Food:
			case SafeInteractionType::Drink:
			case SafeInteractionType::Potion:
			case SafeInteractionType::Smoking:
			case SafeInteractionType::Map:
				return bodyState == BS_ITEMINTERACT;
			case SafeInteractionType::Container:
			case SafeInteractionType::Cooking:
				return bodyState == BS_MOBINTERACT ||
					bodyState == BS_MOBINTERACT_INTERRUPT;
			case SafeInteractionType::Sitting:
			case SafeInteractionType::WaterPipe:
				return bodyState == BS_SIT ||
					bodyState == BS_MOBINTERACT ||
					bodyState == BS_MOBINTERACT_INTERRUPT;
			case SafeInteractionType::Sleeping:
				return bodyState == BS_LIE ||
					bodyState == BS_MOBINTERACT ||
					bodyState == BS_MOBINTERACT_INTERRUPT;
			default:
				return false;
			}
		}

		bool IsNormalSafeInteractionExitBodyState(int bodyState)
		{
			return bodyState >= BS_STAND && bodyState <= BS_SPRINT;
		}

		bool IsNormalSafeInteractionExitActionMode(int actionMode)
		{
			return actionMode >= ANI_ACTION_STAND &&
				actionMode <= ANI_ACTION_DIVE;
		}

		void LogSafeInteractionEvent(
			const char* event,
			const char* reason,
			const SafeInteractionState& state)
		{
			if (!config.showInteractionDebug)
				return;

			Log(
				"SAFE_INTERACTION_DEBUG event=%s type=%s reason=%s "
				"frame=%llu requested=%d applied=%d owner=%p object=%p "
				"class=%s scheme=%s item=%d/%s mainflag=0x%08X "
				"flags=0x%08X start=%llu lastConfirmed=%llu "
				"exitCandidate=%llu grace=%d/%d bodyState=%d "
				"fullBodyState=%d aiState=%d actionMode=%d "
				"weaponMode=%d openinventory=%d animations=%s.",
				event ? event : "CHANGE",
				GetSafeInteractionTypeText(state.type),
				reason ? reason : "unspecified",
				gameFrame,
				requested ? 1 : 0,
				applied ? 1 : 0,
				state.owner,
				state.object,
				state.objectClass[0] != '\0'
					? state.objectClass : "none",
				state.scheme[0] != '\0' ? state.scheme : "none",
				state.instance,
				state.itemName[0] != '\0' ? state.itemName : "none",
				static_cast<unsigned>(state.mainFlag),
				static_cast<unsigned>(state.flags),
				state.startFrame,
				state.lastConfirmedFrame,
				state.exitCandidateFrame,
				state.stableExitFrames,
				config.safeInteractionExitGraceFrames,
				safeInteractionFrameContext.bodyState,
				safeInteractionFrameContext.fullBodyState,
				safeInteractionFrameContext.aiState,
				safeInteractionFrameContext.actionMode,
				safeInteractionFrameContext.weaponMode,
				IsReadable(safeInteractionFrameContext.owner) &&
					safeInteractionFrameContext.owner->openinventory
						? 1 : 0,
				safeInteractionFrameContext.activeAnimations[0] != '\0'
					? safeInteractionFrameContext.activeAnimations
					: "none");
		}

		void ClearSafeInteraction(
			const char* reason,
			bool strongSuspension = false)
		{
			if (safeInteraction.active)
			{
				LogSafeInteractionEvent(
					strongSuspension
						? "STRONG_SUSPENSION"
						: "SESSION_END",
					reason,
					safeInteraction);
			}
			safeInteraction = SafeInteractionState();
		}

		void CaptureSafeInteractionIdentity(
			oCNpc* owner,
			const void* object)
		{
			safeInteraction.object = object;
			safeInteraction.instance =
				safeInteractionFrameContext.itemInstance;
			safeInteraction.mainFlag =
				safeInteractionFrameContext.itemMainFlag;
			safeInteraction.flags =
				safeInteractionFrameContext.itemFlags;
			strncpy_s(
				safeInteraction.objectClass,
				safeInteractionFrameContext.objectClass,
				_TRUNCATE);
			strncpy_s(
				safeInteraction.scheme,
				safeInteractionFrameContext.scheme,
				_TRUNCATE);
			strncpy_s(
				safeInteraction.itemName,
				safeInteractionFrameContext.itemName,
				_TRUNCATE);

			if (safeInteraction.itemName[0] == '\0' &&
				consumptionTracker.owner == owner)
			{
				safeInteraction.object = consumptionTracker.item;
				safeInteraction.instance = consumptionTracker.instance;
				safeInteraction.mainFlag = consumptionTracker.mainFlag;
				safeInteraction.flags = consumptionTracker.flags;
				strncpy_s(
					safeInteraction.itemName,
					consumptionTracker.name,
					_TRUNCATE);
			}
		}

		void BeginSafeInteractionFrameContext(oCNpc* owner)
		{
			safeInteractionFrameContext =
				SafeInteractionFrameContext();
			if (!IsReadable(owner))
				return;

			safeInteractionFrameContext.owner = owner;
			safeInteractionFrameContext.fullBodyState =
				owner->GetBodyState();
			safeInteractionFrameContext.bodyState =
				safeInteractionFrameContext.fullBodyState &
				BS_ONLY_STATE;
			safeInteractionFrameContext.aiState =
				owner->state.curState.index;
			safeInteractionFrameContext.actionMode =
				IsReadable(owner->anictrl)
					? owner->anictrl->GetActionMode()
					: -1;
			safeInteractionFrameContext.weaponMode =
				owner->GetWeaponMode();
			safeInteractionFrameContext.item =
				IsReadable(owner->interactItem)
					? owner->interactItem
					: nullptr;
			oCMobInter* mob = owner->GetInteractMob();
			safeInteractionFrameContext.mob =
				IsReadable(mob)
					? mob
					: nullptr;
			CollectActiveAnimationNames(
				owner,
				safeInteractionFrameContext.activeAnimations,
				sizeof(
					safeInteractionFrameContext.activeAnimations));
		}

		void DescribeSafeInteractionObject()
		{
			oCItem* item = safeInteractionFrameContext.item;
			oCMobInter* mob = safeInteractionFrameContext.mob;
			zCVob* object = mob
				? static_cast<zCVob*>(mob)
				: static_cast<zCVob*>(item);
			if (IsReadable(object))
			{
				zCClassDef* definition = object->_GetClassDef();
				if (IsReadable(definition))
				{
					strncpy_s(
						safeInteractionFrameContext.objectClass,
						definition->className.ToChar(),
						_TRUNCATE);
				}
			}
			if (IsReadable(mob))
			{
				const zSTRING scheme = mob->GetScemeName();
				strncpy_s(
					safeInteractionFrameContext.scheme,
					scheme.ToChar(),
					_TRUNCATE);
			}
			if (IsReadable(item))
			{
				safeInteractionFrameContext.itemInstance =
					item->instanz;
				safeInteractionFrameContext.itemMainFlag =
					item->mainflag;
				safeInteractionFrameContext.itemFlags =
					item->flags;
				const zSTRING scheme = item->GetSchemeName();
				const zSTRING instance = item->GetInstanceName();
				strncpy_s(
					safeInteractionFrameContext.scheme,
					scheme.ToChar(),
					_TRUNCATE);
				strncpy_s(
					safeInteractionFrameContext.itemName,
					instance.ToChar(),
					_TRUNCATE);
			}
		}

		SafeInteractionType UpdateSafeInteraction(
			oCNpc* owner,
			SafeInteractionType rawType,
			bool rawRecognized,
			bool rawUnknownInteraction,
			const void* rawObject)
		{
			safeInteractionFrameContext.rawType = rawType;
			safeInteractionFrameContext.rawRecognized =
				rawRecognized;
			safeInteractionFrameContext.rawEnabled =
				rawRecognized &&
				IsSafeInteractionEnabled(rawType);
			safeInteractionFrameContext.rawUnknownInteraction =
				rawUnknownInteraction;

			if (safeInteraction.active &&
				(safeInteraction.owner != owner ||
					!IsSafeInteractionEnabled(
						safeInteraction.type)))
			{
				ClearSafeInteraction(
					safeInteraction.owner != owner
						? "controlled player changed"
						: "category disabled in configuration",
					true);
			}

			if (rawUnknownInteraction)
			{
				ClearSafeInteraction(
					"unrecognized item or mob interaction",
					true);
				return SafeInteractionType::NoneValue;
			}

			if (rawRecognized)
			{
				if (!IsSafeInteractionEnabled(rawType))
				return SafeInteractionType::NoneValue;

				const bool newSequence =
					!safeInteraction.active ||
					safeInteraction.owner != owner ||
					safeInteraction.type != rawType ||
					(rawObject != nullptr &&
						safeInteraction.object != nullptr &&
						safeInteraction.object != rawObject);
				if (newSequence)
				{
					ClearSafeInteraction(
						"replaced by a new safe interaction");
					safeInteraction = SafeInteractionState();
					safeInteraction.active = true;
					safeInteraction.type = rawType;
					safeInteraction.owner = owner;
					safeInteraction.startFrame = gameFrame;
					CaptureSafeInteractionIdentity(
						owner,
						rawObject);
					LogSafeInteractionEvent(
						"SESSION_START",
						"specific whitelist recognized",
						safeInteraction);
				}
				else if (safeInteraction.exitCandidateFrame != 0)
				{
					LogSafeInteractionEvent(
						"EXIT_CANCELLED",
						"interaction was confirmed again",
						safeInteraction);
				}

				safeInteraction.lastConfirmedFrame = gameFrame;
				safeInteraction.exitCandidateFrame = 0;
				safeInteraction.stableExitFrames = 0;
				return safeInteraction.type;
			}

			if (!safeInteraction.active)
				return SafeInteractionType::NoneValue;

			safeInteractionFrameContext.interactionAnimationActive =
				HasSafeInteractionAnimation(
					safeInteraction.type,
					safeInteractionFrameContext.activeAnimations);
			const bool stateStillConfirmsInteraction =
				IsExpectedInteractionBodyState(
					safeInteraction.type,
					safeInteractionFrameContext.bodyState) ||
				safeInteractionFrameContext.interactionAnimationActive ||
				(AllowsOpenInventory(safeInteraction.type) &&
					owner->openinventory);
			if (stateStillConfirmsInteraction)
			{
				if (safeInteraction.exitCandidateFrame != 0)
				{
					LogSafeInteractionEvent(
						"EXIT_CANCELLED",
						"body state, animation or interface is active",
						safeInteraction);
				}
				safeInteraction.lastConfirmedFrame = gameFrame;
				safeInteraction.exitCandidateFrame = 0;
				safeInteraction.stableExitFrames = 0;
				return safeInteraction.type;
			}

			const bool stableNormalState =
				IsNormalSafeInteractionExitBodyState(
					safeInteractionFrameContext.bodyState) &&
				IsNormalSafeInteractionExitActionMode(
					safeInteractionFrameContext.actionMode);
			if (!stableNormalState)
			{
				safeInteraction.exitCandidateFrame = 0;
				safeInteraction.stableExitFrames = 0;
				return safeInteraction.type;
			}

			if (safeInteraction.exitCandidateFrame == 0)
			{
				safeInteraction.exitCandidateFrame = gameFrame;
				LogSafeInteractionEvent(
					"EXIT_CANDIDATE",
					"stable normal state without matching animation",
					safeInteraction);
			}
			++safeInteraction.stableExitFrames;
			if (safeInteraction.stableExitFrames >
				config.safeInteractionExitGraceFrames)
			{
				ClearSafeInteraction(
					"stable normal state completed exit grace");
				return SafeInteractionType::NoneValue;
			}

			return safeInteraction.type;
		}

		void LogInteractionTransition(bool hardSuspension)
		{
			if (!config.showInteractionDebug)
			{
				interactionDebugSnapshot =
					InteractionDebugSnapshot();
				return;
			}

			const SafeInteractionType effectiveType =
				safeInteraction.active
					? safeInteraction.type
					: SafeInteractionType::NoneValue;
			const bool changed =
				!interactionDebugSnapshot.initialized ||
				interactionDebugSnapshot.hardSuspension !=
					hardSuspension ||
				interactionDebugSnapshot.requested != requested ||
				interactionDebugSnapshot.applied != applied ||
				interactionDebugSnapshot.effectiveType !=
					static_cast<int>(effectiveType);
			if (!changed)
				return;

			const bool hardSuspensionStarted =
				hardSuspension &&
				(!interactionDebugSnapshot.initialized ||
					!interactionDebugSnapshot.hardSuspension);
			const bool hardSuspensionEnded =
				!hardSuspension &&
				interactionDebugSnapshot.initialized &&
				interactionDebugSnapshot.hardSuspension;
			if (hardSuspensionStarted || hardSuspensionEnded)
			{
				Log(
					"SAFE_INTERACTION_DEBUG event=%s type=%s "
					"frame=%llu requested=%d applied=%d "
					"rawRecognized=%d rawEnabled=%d "
					"rawUnknown=%d objectClass=%s scheme=%s "
					"item=%d/%s mainflag=0x%08X flags=0x%08X "
					"bodyState=%d fullBodyState=%d aiState=%d "
					"actionMode=%d weaponMode=%d openinventory=%d "
					"interactionBlocked=%d inventoryBlocked=%d "
					"safeWhitelist=%d hardSuspension=%d "
					"exactSuspend=\"inventoryBlocked || "
					"(interactionBlocked && "
					"!safeInteractionWhitelisted)\" animations=%s.",
					hardSuspensionStarted
						? "STRONG_SUSPENSION"
						: "STRONG_SUSPENSION_END",
					GetSafeInteractionTypeText(effectiveType),
					gameFrame,
					requested ? 1 : 0,
					applied ? 1 : 0,
					safeInteractionFrameContext.rawRecognized ? 1 : 0,
					safeInteractionFrameContext.rawEnabled ? 1 : 0,
					safeInteractionFrameContext.rawUnknownInteraction
						? 1 : 0,
					safeInteractionFrameContext.objectClass[0] != '\0'
						? safeInteractionFrameContext.objectClass
						: "none",
					safeInteractionFrameContext.scheme[0] != '\0'
						? safeInteractionFrameContext.scheme
						: "none",
					safeInteractionFrameContext.itemInstance,
					safeInteractionFrameContext.itemName[0] != '\0'
						? safeInteractionFrameContext.itemName
						: "none",
					static_cast<unsigned>(
						safeInteractionFrameContext.itemMainFlag),
					static_cast<unsigned>(
						safeInteractionFrameContext.itemFlags),
					safeInteractionFrameContext.bodyState,
					safeInteractionFrameContext.fullBodyState,
					safeInteractionFrameContext.aiState,
					safeInteractionFrameContext.actionMode,
					safeInteractionFrameContext.weaponMode,
					IsReadable(safeInteractionFrameContext.owner) &&
						safeInteractionFrameContext.owner->openinventory
							? 1 : 0,
					safeInteractionFrameContext.interactionBlocked
						? 1 : 0,
					safeInteractionFrameContext.inventoryBlocked
						? 1 : 0,
					safeInteractionFrameContext
						.safeInteractionWhitelisted
							? 1 : 0,
					hardSuspension ? 1 : 0,
					safeInteractionFrameContext.activeAnimations[0] !=
							'\0'
						? safeInteractionFrameContext.activeAnimations
						: "none");
			}

			interactionDebugSnapshot.initialized = true;
			interactionDebugSnapshot.hardSuspension =
				hardSuspension;
			interactionDebugSnapshot.requested = requested;
			interactionDebugSnapshot.applied = applied;
			interactionDebugSnapshot.effectiveType =
				static_cast<int>(effectiveType);
		}

		void Suspend()
		{
			if (!applied)
				return;

			if (config.showInteractionDebug &&
				interactionDebugSnapshot.hardSuspension)
			{
				Log(
					"SAFE_INTERACTION_DEBUG event=SUSPENSION_ACTIONS "
					"requested=%d applied=%d actions="
					"reset_smoothing,restore_head_and_body,"
					"restore_FOV,AI_Normal_if_safe.",
					requested ? 1 : 0,
					applied ? 1 : 0);
			}
			ResetPositionSmoothing("camera suspension");
			RestorePlayerVisuals();
			RestoreFov();

			zCAICamera* currentCamera = zCAICamera::GetCurrent();
			bool aiNormalCalled = false;
			if (nativeFirstPersonEnabled &&
				IsReadable(activeCamera) &&
				currentCamera == activeCamera)
			{
				activeCamera->firstPerson = 0;
				if (!activeCamera->inCutsceneMode &&
					activeCamera->dialogCam == nullptr)
				{
					activeCamera->AI_Normal();
					aiNormalCalled = true;
					Log("ACTION AI_Normal: camera=%p.", activeCamera);
				}
			}

			nativeFirstPersonEnabled = false;
			applied = false;
			activeCamera = nullptr;
			activeCameraVob = nullptr;
			activePlayer = nullptr;
			cachedModel = nullptr;
			cachedHeadNode = nullptr;
			headFrameSuspensionLogged = false;
			literalFrame = 0;
			if (config.showInteractionDebug)
			{
				Log(
					"SAFE_INTERACTION_DEBUG event=SUSPEND_COMPLETE "
					"requested=%d applied=%d aiNormal=%d actions="
					"restore_head_and_body,restore_FOV,"
					"AI_Normal_if_safe,reset_position_smoothing.",
					requested ? 1 : 0,
					applied ? 1 : 0,
					aiNormalCalled ? 1 : 0);
			}
		}

		bool RefreshHeadNode(oCNpc* owner)
		{
			if (!IsReadable(owner))
				return false;

			zCModel* model = owner->GetModel();
			if (!IsReadable(model))
			{
				cachedModel = nullptr;
				cachedHeadNode = nullptr;
				return false;
			}

			if (model != cachedModel ||
				!IsModelNodeCurrent(model, cachedHeadNode))
			{
				cachedModel = model;
				zSTRING headNodeName("BIP01 HEAD");
				cachedHeadNode = model->SearchNode(headNodeName);
			}

			return IsReadable(cachedHeadNode);
		}

		BlockReason EvaluateContext(zCAICamera*& camera)
		{
			camera = nullptr;
			BeginSafeInteractionFrameContext(nullptr);

			if (!compatibleExecutable)
				return BlockReason::IncompatibleExecutable;
			if (doAIHook == nullptr)
				return BlockReason::HookUnavailable;
			if (!requested)
				return BlockReason::NotRequested;
			if (loading)
				return BlockReason::Loading;
			if (saving)
				return BlockReason::Saving;
			if (paused)
				return BlockReason::Paused;
			if (menu)
				return BlockReason::Menu;
			if (!IsReadable(ogame) ||
				!IsReadable(ogame->world) ||
				ogame->inLoadSaveGame ||
				ogame->inLevelChange ||
				ogame->loadNextLevel)
				return BlockReason::GameUnavailable;
			if (ogame->IsOnPause())
				return BlockReason::Paused;
			if (!IsReadable(player))
				return BlockReason::PlayerUnavailable;
			BeginSafeInteractionFrameContext(player);
			if (player->homeWorld != ogame->world)
				return BlockReason::DifferentWorld;
			if (player->IsDead() || player->IsUnconscious())
				return BlockReason::PlayerIncapacitated;
			if (player->IsInGlobalCutscene())
				return BlockReason::Cutscene;

			const int fullBodyState =
				safeInteractionFrameContext.fullBodyState;
			const int bodyState =
				safeInteractionFrameContext.bodyState;
			oCMobInter* interactMob =
				safeInteractionFrameContext.mob;
			const bool hasInteractionMob =
				IsReadable(interactMob);

			SafeInteractionType rawType =
				SafeInteractionType::NoneValue;
			bool rawRecognized = false;
			bool rawUnknownInteraction = false;
			const void* rawObject = nullptr;
			if (hasInteractionMob)
			{
				rawType = ClassifySafeMob(
					interactMob,
					safeInteractionFrameContext.container);
				rawRecognized =
					rawType != SafeInteractionType::NoneValue;
				rawUnknownInteraction = !rawRecognized;
				rawObject = interactMob;
			}
			else
			{
				if (bodyState == BS_TAKEITEM)
				{
					rawType = SafeInteractionType::Pickup;
					rawRecognized = true;
					zCVob* focus = player->GetFocusVob();
					oCItem* focusItem =
						IsReadable(focus)
							? zDYNAMIC_CAST<oCItem>(focus)
							: nullptr;
					if (IsReadable(focusItem))
						safeInteractionFrameContext.item =
							focusItem;
					rawObject =
						safeInteractionFrameContext.item;
				}
				else if (IsReadable(
					safeInteractionFrameContext.item))
				{
					rawType = ClassifySafeItem(
						safeInteractionFrameContext.item);
					rawRecognized =
						rawType != SafeInteractionType::NoneValue;
					rawUnknownInteraction =
						bodyState == BS_ITEMINTERACT &&
						!rawRecognized;
					rawObject =
						safeInteractionFrameContext.item;
				}

				if (!rawRecognized &&
					!rawUnknownInteraction)
				{
					oCItem* consumptionItem = nullptr;
					const ConsumptionKind consumptionKind =
						ResolveConsumption(
							player,
							bodyState,
							consumptionItem);
					rawType =
						ToSafeInteractionType(
							consumptionKind);
					rawRecognized =
						rawType != SafeInteractionType::NoneValue;
					if (rawRecognized)
					{
						if (IsReadable(consumptionItem))
							safeInteractionFrameContext.item =
								consumptionItem;
						rawObject = consumptionItem
							? static_cast<const void*>(
								consumptionItem)
							: static_cast<const void*>(
								consumptionTracker.item);
					}
				}
			}

			DescribeSafeInteractionObject();
			if (rawRecognized &&
				!IsReadable(safeInteractionFrameContext.item) &&
				consumptionTracker.owner == player)
			{
				safeInteractionFrameContext.itemInstance =
					consumptionTracker.instance;
				safeInteractionFrameContext.itemMainFlag =
					consumptionTracker.mainFlag;
				safeInteractionFrameContext.itemFlags =
					consumptionTracker.flags;
				strncpy_s(
					safeInteractionFrameContext.itemName,
					consumptionTracker.name,
					_TRUNCATE);
			}
			const SafeInteractionType effectiveType =
				UpdateSafeInteraction(
					player,
					rawType,
					rawRecognized,
					rawUnknownInteraction,
					rawObject);
			safeInteractionFrameContext.effectiveType =
				effectiveType;
			const bool interactionBlocked =
				hasInteractionMob ||
				bodyState == BS_SIT ||
				bodyState == BS_LIE ||
				(bodyState >= BS_INVENTORY &&
					bodyState <= BS_PICKPOCKET);
			const bool safeInteractionWhitelisted =
				safeInteraction.active &&
				effectiveType != SafeInteractionType::NoneValue;
			const bool inventoryBlocked =
				player->openinventory &&
				(!safeInteractionWhitelisted ||
					!AllowsOpenInventory(effectiveType));
			const bool hardSuspension =
				inventoryBlocked ||
				(interactionBlocked &&
					!safeInteractionWhitelisted);
			safeInteractionFrameContext.interactionBlocked =
				interactionBlocked;
			safeInteractionFrameContext.inventoryBlocked =
				inventoryBlocked;
			safeInteractionFrameContext.safeInteractionWhitelisted =
				safeInteractionWhitelisted;
			safeInteractionFrameContext.hardSuspension =
				hardSuspension;
			LogInteractionTransition(hardSuspension);
			if (inventoryBlocked)
				return BlockReason::Inventory;
			if (hardSuspension)
				return BlockReason::Interaction;

			if ((fullBodyState &
					(BS_MOD_CONTROLLED |
						BS_MOD_TRANSFORMED |
						BS_MOD_CONTROLLING)) != 0)
				return BlockReason::UnsafeBodyState;

			if (bodyState == BS_UNCONSCIOUS ||
				bodyState == BS_DEAD ||
				bodyState == BS_PETRIFIED ||
				bodyState == BS_CONTROLLING)
				return BlockReason::UnsafeBodyState;

			camera = zCAICamera::GetCurrent();
			if (!IsReadable(camera) || !IsReadable(camera->camVob))
				return BlockReason::CameraUnavailable;
			if (camera->target != nullptr && camera->target != player)
				return BlockReason::CameraTarget;
			if (camera->inCutsceneMode)
				return BlockReason::Cutscene;
			if (camera->dialogCam != nullptr)
				return BlockReason::Dialogue;

			oCInformationManager& informationManager =
				oCInformationManager::GetInformationManager();
			if (IsReadable(&informationManager) &&
				!informationManager.HasFinished())
				return BlockReason::Dialogue;

			if (!RefreshHeadNode(player))
				return BlockReason::HeadNodeUnavailable;

			return BlockReason::NoneValue;
		}

		void Apply(zCAICamera* camera)
		{
			ResetPositionSmoothing("first-person activation or resume");
			activeCamera = camera;
			activeCameraVob = camera->camVob;
			activePlayer = player;

			camera->firstPerson = 1;
			camera->AI_FirstPerson();
			nativeFirstPersonEnabled = true;
			Log("ACTION AI_FirstPerson: camera=%p.", camera);

			ApplyPlayerVisuals(player, cachedModel, cachedHeadNode);

			CaptureAndApplyFov();

			applied = true;
			headFrameSuspensionLogged = false;
			literalFrame = 0;
			if (config.showInteractionDebug)
			{
				Log(
					"SAFE_INTERACTION_DEBUG event=RESUME_COMPLETE "
					"requested=%d applied=%d actions="
					"AI_FirstPerson,hide_head_and_attachments,"
					"apply_FOV,reset_position_smoothing.",
					requested ? 1 : 0,
					applied ? 1 : 0);
			}
			Log(
				"First-person camera applied: game yaw plus "
				"attenuated BIP01 HEAD residual Y/P/R="
				"%.3f/%.3f/%.3f, mouse pitch=%.3f degrees, "
				"height/horizontalForward=%.3f/%.3f, "
				"neck=%d/%.1f..%.1f/%.3f.",
				config.headYawInfluence,
				config.headPitchInfluence,
				config.headRollInfluence,
				pitchDegrees,
				config.cameraHeightOffset,
				config.cameraForwardOffset,
				config.enableNeckCompensation ? 1 : 0,
				config.neckForwardStartPitch,
				config.neckForwardFullPitch,
				config.neckForwardMaximum);
		}

		void UpdateState()
		{
			zCAICamera* camera = nullptr;
			const BlockReason reason = EvaluateContext(camera);
			SetReason(reason);

			if (reason != BlockReason::NoneValue)
			{
				ClearSafeInteraction(
					GetBlockReasonText(reason),
					true);
				Suspend();
				return;
			}

			const bool renderCameraReplaced =
				applied &&
				activeRenderCamera &&
				IsReadable(ogame) &&
				ogame->camera != activeRenderCamera;
			const bool cameraVobReplaced =
				applied &&
				IsReadable(activeCamera) &&
				activeCamera->camVob != activeCameraVob;
			if (applied &&
				(activeCamera != camera ||
					activePlayer != player ||
					renderCameraReplaced ||
					cameraVobReplaced))
				Suspend();
			if (!applied)
				Apply(camera);
			if (applied &&
				playerVisualMode == PlayerVisualMode::SelectiveHead)
				ReconcileSelectivePlayerVisuals(
					cachedModel,
					cachedHeadNode);
		}

		const zMAT4& GetCameraAxisCorrection()
		{
			// Neutral animated head basis:
			//   head.Right = worldUp
			//   head.Up    points opposite to playerRight
			//   head.At    = playerForward
			// ZenGin camera basis is Right/Up/At in columns 0/1/2.
			// Therefore camera.Right=-head.Up, camera.Up=head.Right and
			// camera.At=head.At: a fixed -90 degree local-Z rotation.
			static const zMAT4 correction(
				zVEC4(0.0f, 1.0f, 0.0f, 0.0f),
				zVEC4(-1.0f, 0.0f, 0.0f, 0.0f),
				zVEC4(0.0f, 0.0f, 1.0f, 0.0f),
				zVEC4(0.0f, 0.0f, 0.0f, 1.0f));
			return correction;
		}

		zMAT4 GetLocalPitchRotation()
		{
			const float radians = pitchDegrees * DegreesToRadians;
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);

			// Row-major storage, column-vector multiplication. This is a
			// local rotation around the already-corrected camera Right/+X.
			// Positive input Y (mouse down in DirectInput) produces positive
			// pitch and rotates camera.At toward -camera.Up.
			return zMAT4(
				zVEC4(1.0f, 0.0f, 0.0f, 0.0f),
				zVEC4(0.0f, cosine, -sine, 0.0f),
				zVEC4(0.0f, sine, cosine, 0.0f),
				zVEC4(0.0f, 0.0f, 0.0f, 1.0f));
		}

		void ResetPitch(const char* reason)
		{
			pitchDegrees = 0.0f;
			pitchBeforeClamp = 0.0f;
			lastMouseDeltaY = 0.0f;
			pitchInputFrame = 0;
			Log("Pitch reset: reason=%s.", reason);
		}

		void TrackPitchOwner()
		{
			if (!IsReadable(player) || player == pitchOwner)
				return;

			ClearSafeInteraction(
				"controlled player changed",
				true);
			consumptionTracker = ConsumptionTracker();
			pitchOwner = player;
			ResetPitch("controlled player changed");
			ResetPositionSmoothing("controlled player changed");
		}

		void UpdatePitchInput()
		{
			if (!applied || !IsReadable(zinput))
				return;

			float mouseX = 0.0f;
			float mouseY = 0.0f;
			float mouseWheel = 0.0f;
			zinput->GetMousePos(mouseX, mouseY, mouseWheel);

			lastMouseDeltaY = mouseY;
			const float direction =
				config.invertMouseY ? -1.0f : 1.0f;
			const float deltaDegrees =
				mouseY *
				MouseDegreesPerInputUnit *
				config.mouseSensitivityY *
				direction;
			pitchBeforeClamp = pitchDegrees + deltaDegrees;
			pitchDegrees = ClampValue(
				pitchBeforeClamp,
				config.pitchMinimum,
				config.pitchMaximum);
			++pitchInputFrame;

			// mouseX is deliberately neither interpreted nor written. The
			// original oCAIHuman path reads the same non-consuming delta and
			// retains sole ownership of player yaw.
			(void)mouseX;
			(void)mouseWheel;
		}

		bool IsFiniteMatrix(const zMAT4& matrix)
		{
			for (int row = 0; row < 4; ++row)
			{
				for (int column = 0; column < 4; ++column)
				{
					if (!std::isfinite(matrix.v[row][column]))
						return false;
				}
			}
			return true;
		}

		float GetBasisDeterminant(const zMAT4& matrix)
		{
			const zVEC3 right = matrix.GetRightVector();
			const zVEC3 up = matrix.GetUpVector();
			const zVEC3 at = matrix.GetAtVector();
			return right.Dot(up.Cross(at));
		}

		bool IsFiniteVector(const zVEC3& vector)
		{
			return
				std::isfinite(vector[VX]) &&
				std::isfinite(vector[VY]) &&
				std::isfinite(vector[VZ]);
		}

		bool TryGetFrameDeltaTime(float& deltaTime)
		{
			deltaTime = 0.0f;
			if (!IsReadable(ztimer) ||
				!std::isfinite(ztimer->frameTimeFloat) ||
				ztimer->frameTimeFloat < 0.0f)
				return false;

			deltaTime =
				ztimer->frameTimeFloat * MillisecondsToSeconds;
			return std::isfinite(deltaTime);
		}

		float WrapRadians(float angle)
		{
			while (angle > Pi)
				angle -= TwoPi;
			while (angle < -Pi)
				angle += TwoPi;
			return angle;
		}

		float SmoothAngle(float current, float target, float alpha)
		{
			return WrapRadians(
				current + WrapRadians(target - current) * alpha);
		}

		zMAT4 GetLocalYawRotation(float radians)
		{
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return zMAT4(
				zVEC4(cosine, 0.0f, sine, 0.0f),
				zVEC4(0.0f, 1.0f, 0.0f, 0.0f),
				zVEC4(-sine, 0.0f, cosine, 0.0f),
				zVEC4(0.0f, 0.0f, 0.0f, 1.0f));
		}

		zMAT4 GetLocalHeadPitchRotation(float radians)
		{
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return zMAT4(
				zVEC4(1.0f, 0.0f, 0.0f, 0.0f),
				zVEC4(0.0f, cosine, -sine, 0.0f),
				zVEC4(0.0f, sine, cosine, 0.0f),
				zVEC4(0.0f, 0.0f, 0.0f, 1.0f));
		}

		zMAT4 GetLocalRollRotation(float radians)
		{
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return zMAT4(
				zVEC4(cosine, -sine, 0.0f, 0.0f),
				zVEC4(sine, cosine, 0.0f, 0.0f),
				zVEC4(0.0f, 0.0f, 1.0f, 0.0f),
				zVEC4(0.0f, 0.0f, 0.0f, 1.0f));
		}

		bool BuildControlCameraWorld(
			const zMAT4& headCameraWorld,
			zMAT4& controlCameraWorld)
		{
			zVEC3 controlForward =
				activePlayer->GetAtVectorWorld();
			controlForward[VY] = 0.0f;
			const float forwardLength = controlForward.Length();
			if (!IsFiniteVector(controlForward) ||
				!std::isfinite(forwardLength) ||
				forwardLength < 0.001f)
				return false;
			controlForward /= forwardLength;

			const zVEC3 worldUp(0.0f, 1.0f, 0.0f);
			zVEC3 controlRight = worldUp.Cross(controlForward);
			const float rightLength = controlRight.Length();
			if (!IsFiniteVector(controlRight) ||
				!std::isfinite(rightLength) ||
				rightLength < 0.001f)
				return false;
			controlRight /= rightLength;

			zVEC3 controlUp = controlForward.Cross(controlRight);
			const float upLength = controlUp.Length();
			if (!IsFiniteVector(controlUp) ||
				!std::isfinite(upLength) ||
				upLength < 0.001f)
				return false;
			controlUp /= upLength;

			controlCameraWorld = headCameraWorld;
			controlCameraWorld.SetRightVector(controlRight);
			controlCameraWorld.SetUpVector(controlUp);
			controlCameraWorld.SetAtVector(controlForward);
			return IsFiniteMatrix(controlCameraWorld);
		}

		bool ResolveResidualHeadRotation(
			const zMAT4& headCameraWorld,
			const zMAT4& controlCameraWorld,
			RotationFrame& frame,
			zMAT4& residualRotation)
		{
			frame = RotationFrame();

			const zVEC3 controlRight =
				controlCameraWorld.GetRightVector();
			const zVEC3 controlUp =
				controlCameraWorld.GetUpVector();
			const zVEC3 controlForward =
				controlCameraWorld.GetAtVector();
			const zVEC3 headRight =
				headCameraWorld.GetRightVector();
			const zVEC3 headUp =
				headCameraWorld.GetUpVector();
			const zVEC3 headForward =
				headCameraWorld.GetAtVector();

			// R = controlBasis^T * animatedHeadBasis, decomposed as
			// localYaw(Y) * localPitch(X) * localRoll(Z).
			const float r02 = controlRight.Dot(headForward);
			const float r22 = controlForward.Dot(headForward);
			const float r12 = controlUp.Dot(headForward);
			const float r10 = controlUp.Dot(headRight);
			const float r11 = controlUp.Dot(headUp);
			frame.measuredYaw = std::atan2(r02, r22);
			frame.measuredPitch = std::asin(
				ClampValue(-r12, -1.0f, 1.0f));
			frame.measuredRoll = std::atan2(r10, r11);

			if (!std::isfinite(frame.measuredYaw) ||
				!std::isfinite(frame.measuredPitch) ||
				!std::isfinite(frame.measuredRoll))
				return false;

			frame.targetYaw =
				frame.measuredYaw * config.headYawInfluence;
			frame.targetPitch =
				frame.measuredPitch * config.headPitchInfluence;
			frame.targetRoll =
				frame.measuredRoll * config.headRollInfluence;
			frame.snapped = !headRotationSmoothingInitialized;
			frame.snapReason = pendingRotationResetReason;

			if (frame.snapped || !config.enableHeadRotationSmoothing)
			{
				smoothedHeadYawRadians = frame.targetYaw;
				smoothedHeadPitchRadians = frame.targetPitch;
				smoothedHeadRollRadians = frame.targetRoll;
				headRotationSmoothingInitialized = true;
			}
			else if (!TryGetFrameDeltaTime(frame.deltaTime))
			{
				smoothedHeadYawRadians = frame.targetYaw;
				smoothedHeadPitchRadians = frame.targetPitch;
				smoothedHeadRollRadians = frame.targetRoll;
				frame.snapped = true;
				frame.snapReason = "invalid engine frame time";
			}
			else
			{
				frame.alpha =
					1.0f -
					std::exp(
						-frame.deltaTime /
						config.rotationSmoothingTime);
				smoothedHeadYawRadians = SmoothAngle(
					smoothedHeadYawRadians,
					frame.targetYaw,
					frame.alpha);
				smoothedHeadPitchRadians = SmoothAngle(
					smoothedHeadPitchRadians,
					frame.targetPitch,
					frame.alpha);
				smoothedHeadRollRadians = SmoothAngle(
					smoothedHeadRollRadians,
					frame.targetRoll,
					frame.alpha);
			}

			// Exact zero influence is a hard axis lock, not an asymptotic
			// approach. In particular this guarantees that the animation
			// contributes no local-Z roll with the default configuration.
			if (config.headYawInfluence == 0.0f)
				smoothedHeadYawRadians = 0.0f;
			if (config.headPitchInfluence == 0.0f)
				smoothedHeadPitchRadians = 0.0f;
			if (config.headRollInfluence == 0.0f)
				smoothedHeadRollRadians = 0.0f;

			frame.appliedYaw = smoothedHeadYawRadians;
			frame.appliedPitch = smoothedHeadPitchRadians;
			frame.appliedRoll = smoothedHeadRollRadians;
			pendingRotationResetReason = nullptr;

			residualRotation =
				GetLocalYawRotation(frame.appliedYaw) *
				GetLocalHeadPitchRotation(frame.appliedPitch) *
				GetLocalRollRotation(frame.appliedRoll);
			return IsFiniteMatrix(residualRotation);
		}

		zVEC3 ResolveSmoothedCameraPosition(
			const zVEC3& headPosition,
			PositionFrame& frame)
		{
			frame = PositionFrame();
			const zVEC3 playerPosition =
				activePlayer->GetPositionWorld();
			const zVEC3 headOffset =
				headPosition - playerPosition;
			const zVEC3 worldUp(0.0f, 1.0f, 0.0f);

			if (!IsFiniteVector(playerPosition) ||
				!IsFiniteVector(headOffset))
			{
				ResetPositionSmoothing("invalid position input");
				frame.playerPosition = playerPosition;
				frame.headPosition = headPosition;
				frame.headOffset = headOffset;
				frame.targetOffset = headOffset;
				frame.smoothedOffset = headOffset;
				frame.snapped = true;
				frame.snapReason = "invalid position input";
				return
					headPosition +
					worldUp * zVEC3(config.cameraHeightOffset);
			}

			if (positionSmoothingInitialized &&
				smoothedPositionOwner != activePlayer)
				ResetPositionSmoothing("controlled player changed");
			else if (positionSmoothingInitialized &&
				smoothedPositionModel != cachedModel)
				ResetPositionSmoothing("player model recreated");
			else if (positionSmoothingInitialized &&
				smoothedPositionHeadNode != cachedHeadNode)
				ResetPositionSmoothing("BIP01 HEAD node changed");

			if (positionSmoothingInitialized)
			{
				const float playerTravel =
					playerPosition.Distance(previousPlayerPosition);
				const float headTravel =
					headPosition.Distance(previousHeadPosition);
				const bool teleportSnap =
					playerTravel > config.teleportSnapDistance ||
					headTravel > config.teleportSnapDistance;
				if (teleportSnap)
					ResetPositionSmoothing(
						"player or head teleport threshold exceeded");
			}

			frame.snapped = !positionSmoothingInitialized;
			frame.snapReason = pendingPositionResetReason;
			frame.targetOffset = headOffset;
			if (frame.snapped || !config.enablePositionSmoothing)
			{
				smoothedHeadOffset = headOffset;
				positionSmoothingInitialized = true;
			}
			else
			{
				// The stable filtered offset is the local anchor. Only the
				// current animated displacement away from it receives the
				// configured influence before entering the low-pass filter.
				frame.targetOffset =
					smoothedHeadOffset +
					(headOffset - smoothedHeadOffset) *
						zVEC3(config.headPositionInfluence);

				if (!TryGetFrameDeltaTime(frame.deltaTime))
				{
					smoothedHeadOffset = headOffset;
					frame.targetOffset = headOffset;
					frame.snapped = true;
					frame.snapReason = "invalid engine frame time";
				}
				else
				{
					frame.alpha =
						1.0f -
						std::exp(
							-frame.deltaTime /
							config.positionSmoothingTime);
					const zVEC3 targetDelta =
						frame.targetOffset - smoothedHeadOffset;
					smoothedHeadOffset +=
						targetDelta * zVEC3(frame.alpha);

					const zVEC3 lagVector =
						smoothedHeadOffset - headOffset;
					const float lag = lagVector.Length();
					if (lag > config.maximumPositionLag &&
						lag > 0.0f)
					{
						smoothedHeadOffset =
							headOffset +
							lagVector *
								zVEC3(config.maximumPositionLag / lag);
					}
				}
			}

			previousPlayerPosition = playerPosition;
			previousHeadPosition = headPosition;
			smoothedPositionOwner = activePlayer;
			smoothedPositionModel = cachedModel;
			smoothedPositionHeadNode = cachedHeadNode;

			const zVEC3 finalPosition =
				playerPosition +
				smoothedHeadOffset +
				worldUp * zVEC3(config.cameraHeightOffset);

			frame.playerPosition = playerPosition;
			frame.headPosition = headPosition;
			frame.headOffset = headOffset;
			frame.smoothedOffset = smoothedHeadOffset;
			frame.lag = smoothedHeadOffset.Distance(headOffset);

			pendingPositionResetReason = nullptr;
			return finalPosition;
		}

		bool ResolveFinalCameraPosition(
			const zVEC3& cameraBasePosition,
			const zMAT4& cameraWorld,
			const zMAT4& controlCameraWorld,
			NeckFrame& frame,
			zVEC3& finalCameraPosition)
		{
			frame = NeckFrame();
			zVEC3 horizontalForward = cameraWorld.GetAtVector();
			horizontalForward[VY] = 0.0f;
			float horizontalLength = horizontalForward.Length();
			const bool cameraForwardValid =
				IsFiniteVector(horizontalForward) &&
				std::isfinite(horizontalLength) &&
				horizontalLength >= HorizontalForwardEpsilon;

			if (cameraForwardValid)
			{
				horizontalForward /= horizontalLength;
				lastHorizontalForward = horizontalForward;
				lastHorizontalForwardValid = true;
			}
			else if (lastHorizontalForwardValid &&
				IsFiniteVector(lastHorizontalForward))
			{
				horizontalForward = lastHorizontalForward;
				frame.usedFallback = true;
			}
			else
			{
				// The control basis is built from the player's projected
				// world forward, so this is also the body-forward fallback.
				horizontalForward =
					controlCameraWorld.GetAtVector();
				horizontalForward[VY] = 0.0f;
				horizontalLength = horizontalForward.Length();
				if (!IsFiniteVector(horizontalForward) ||
					!std::isfinite(horizontalLength) ||
					horizontalLength <
						HorizontalForwardEpsilon)
					return false;

				horizontalForward /= horizontalLength;
				lastHorizontalForward = horizontalForward;
				lastHorizontalForwardValid = true;
				frame.usedFallback = true;
			}

			float neckFactor = 0.0f;
			if (config.enableNeckCompensation)
			{
				const float pitchRange =
					config.neckForwardFullPitch -
					config.neckForwardStartPitch;
				const float linearFactor = ClampValue(
					(pitchDegrees -
						config.neckForwardStartPitch) /
						pitchRange,
					0.0f,
					1.0f);
				neckFactor =
					linearFactor *
					linearFactor *
					(3.0f - 2.0f * linearFactor);
			}

			frame.horizontalForward = horizontalForward;
			frame.factor = neckFactor;
			frame.dynamicDistance =
				config.neckForwardMaximum * neckFactor;
			finalCameraPosition =
				cameraBasePosition +
				horizontalForward *
					zVEC3(
						config.cameraForwardOffset +
						frame.dynamicDistance);
			return IsFiniteVector(finalCameraPosition);
		}

		void LogSmoothingDebug(
			const PositionFrame& frame,
			const NeckFrame& neckFrame,
			const zVEC3& finalPosition)
		{
			if (!config.showSmoothingDebug ||
				smoothingDebugFrames >= SmoothingDebugLogLimit)
				return;

			const bool relevantChange =
				!positionDebugSnapshot.initialized ||
				frame.snapped ||
				frame.headOffset.Distance(
					positionDebugSnapshot.headOffset) >=
					PositionDebugThreshold ||
				frame.targetOffset.Distance(
					positionDebugSnapshot.targetOffset) >=
					PositionDebugThreshold ||
				frame.smoothedOffset.Distance(
					positionDebugSnapshot.smoothedOffset) >=
					PositionDebugThreshold;
			if (!relevantChange)
				return;

			Log(
				"SMOOTHING_DEBUG event=%d snapped=%d reason=%s "
				"dt=%.6f alpha=%.6f influence=%.3f "
				"player=%.3f,%.3f,%.3f "
				"headOffset=%.3f,%.3f,%.3f "
				"targetOffset=%.3f,%.3f,%.3f "
				"smoothedOffset=%.3f,%.3f,%.3f lag=%.3f "
				"height=%.3f forward=%.3f "
				"horizontalForward=%.5f,%.5f,%.5f "
				"neck=%d/%.3f/%.3f fallback=%d "
				"final=%.3f,%.3f,%.3f.",
				smoothingDebugFrames + 1,
				frame.snapped ? 1 : 0,
				frame.snapped && frame.snapReason ?
					frame.snapReason : "none",
				frame.deltaTime,
				frame.alpha,
				config.headPositionInfluence,
				frame.playerPosition[VX],
				frame.playerPosition[VY],
				frame.playerPosition[VZ],
				frame.headOffset[VX],
				frame.headOffset[VY],
				frame.headOffset[VZ],
				frame.targetOffset[VX],
				frame.targetOffset[VY],
				frame.targetOffset[VZ],
				frame.smoothedOffset[VX],
				frame.smoothedOffset[VY],
				frame.smoothedOffset[VZ],
				frame.lag,
				config.cameraHeightOffset,
				config.cameraForwardOffset,
				neckFrame.horizontalForward[VX],
				neckFrame.horizontalForward[VY],
				neckFrame.horizontalForward[VZ],
				config.enableNeckCompensation ? 1 : 0,
				neckFrame.factor,
				neckFrame.dynamicDistance,
				neckFrame.usedFallback ? 1 : 0,
				finalPosition[VX],
				finalPosition[VY],
				finalPosition[VZ]);

			positionDebugSnapshot.initialized = true;
			positionDebugSnapshot.headOffset = frame.headOffset;
			positionDebugSnapshot.targetOffset = frame.targetOffset;
			positionDebugSnapshot.smoothedOffset = frame.smoothedOffset;
			++smoothingDebugFrames;
			if (smoothingDebugFrames == SmoothingDebugLogLimit)
				Log(
					"Smoothing debug log limit reached; "
					"change-driven trace stopped.");
		}

		void LogRotationDebug(
			const RotationFrame& frame,
			const zMAT4& cameraWorld)
		{
			if (!config.showRotationDebug ||
				rotationDebugFrames >= RotationDebugLogLimit)
				return;

			const auto changed = [](float left, float right)
			{
				return
					std::fabs(
						WrapRadians(left - right) *
							RadiansToDegrees) >=
					RotationDebugThresholdDegrees;
			};
			const bool relevantChange =
				!rotationDebugSnapshot.initialized ||
				frame.snapped ||
				changed(
					frame.measuredYaw,
					rotationDebugSnapshot.measuredYaw) ||
				changed(
					frame.measuredPitch,
					rotationDebugSnapshot.measuredPitch) ||
				changed(
					frame.measuredRoll,
					rotationDebugSnapshot.measuredRoll) ||
				changed(
					frame.appliedYaw,
					rotationDebugSnapshot.appliedYaw) ||
				changed(
					frame.appliedPitch,
					rotationDebugSnapshot.appliedPitch) ||
				changed(
					frame.appliedRoll,
					rotationDebugSnapshot.appliedRoll);
			if (!relevantChange)
				return;

			const zVEC3 finalPosition =
				cameraWorld.GetTranslation();
			const zVEC3 finalRight =
				cameraWorld.GetRightVector();
			const zVEC3 finalUp =
				cameraWorld.GetUpVector();
			const zVEC3 finalForward =
				cameraWorld.GetAtVector();
			Log(
				"ROTATION_DEBUG event=%d snapped=%d reason=%s "
				"dt=%.6f alpha=%.6f "
				"measuredYPR=%.3f,%.3f,%.3f "
				"influenceYPR=%.3f,%.3f,%.3f "
				"appliedYPR=%.3f,%.3f,%.3f "
				"finalPosition=%.3f,%.3f,%.3f "
				"right=%.5f,%.5f,%.5f "
				"up=%.5f,%.5f,%.5f "
				"forward=%.5f,%.5f,%.5f.",
				rotationDebugFrames + 1,
				frame.snapped ? 1 : 0,
				frame.snapped && frame.snapReason ?
					frame.snapReason : "none",
				frame.deltaTime,
				frame.alpha,
				frame.measuredYaw * RadiansToDegrees,
				frame.measuredPitch * RadiansToDegrees,
				frame.measuredRoll * RadiansToDegrees,
				config.headYawInfluence,
				config.headPitchInfluence,
				config.headRollInfluence,
				frame.appliedYaw * RadiansToDegrees,
				frame.appliedPitch * RadiansToDegrees,
				frame.appliedRoll * RadiansToDegrees,
				finalPosition[VX],
				finalPosition[VY],
				finalPosition[VZ],
				finalRight[VX],
				finalRight[VY],
				finalRight[VZ],
				finalUp[VX],
				finalUp[VY],
				finalUp[VZ],
				finalForward[VX],
				finalForward[VY],
				finalForward[VZ]);

			rotationDebugSnapshot.initialized = true;
			rotationDebugSnapshot.measuredYaw = frame.measuredYaw;
			rotationDebugSnapshot.measuredPitch = frame.measuredPitch;
			rotationDebugSnapshot.measuredRoll = frame.measuredRoll;
			rotationDebugSnapshot.appliedYaw = frame.appliedYaw;
			rotationDebugSnapshot.appliedPitch = frame.appliedPitch;
			rotationDebugSnapshot.appliedRoll = frame.appliedRoll;
			++rotationDebugFrames;
			if (rotationDebugFrames == RotationDebugLogLimit)
				Log(
					"Rotation debug log limit reached; "
					"change-driven trace stopped.");
		}

		void ApplyLiteralHeadCamera(
			zCAICamera* camera,
			zCVob* hostVob)
		{
			if (!requested ||
				!applied ||
				camera != activeCamera ||
				!IsReadable(camera) ||
				!IsReadable(hostVob) ||
				hostVob != activeCameraVob ||
				camera->camVob != hostVob ||
				!IsReadable(activePlayer) ||
				activePlayer != player)
				return;

			EnsureSelectiveBodyVisible(
				"native zCAICamera::DoAI target fade corrected",
				true);

			// The original DoAI forces the active camera back to its native
			// 90-degree setting. Correct only a measured divergence, at the
			// already-authoritative post-original point.
			EnsureTargetFov("post_doai");

			if (!RefreshHeadNode(activePlayer))
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"BIP01 HEAD is unavailable; no fallback used.");
					headFrameSuspensionLogged = true;
				}
				return;
			}

			zMAT4 headWorld =
				activePlayer->GetTrafoModelNodeToWorld(cachedHeadNode);
			zMAT4 headCameraWorld =
				headWorld * GetCameraAxisCorrection();
			const zMAT4 localPitchRotation =
				GetLocalPitchRotation();
			if (!IsFiniteMatrix(headWorld) ||
				!IsFiniteMatrix(headCameraWorld) ||
				!IsFiniteMatrix(localPitchRotation))
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"invalid BIP01 HEAD world transform; "
						"no fallback used.");
					headFrameSuspensionLogged = true;
				}
				return;
			}

			zMAT4 controlCameraWorld;
			if (!BuildControlCameraWorld(
					headCameraWorld,
					controlCameraWorld))
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"invalid player control yaw basis; "
						"no fallback used.");
					headFrameSuspensionLogged = true;
				}
				return;
			}

			PositionFrame positionFrame;
			const zVEC3 cameraBasePosition =
				ResolveSmoothedCameraPosition(
					headWorld.GetTranslation(),
					positionFrame);

			RotationFrame rotationFrame;
			zMAT4 residualHeadRotation;
			if (!ResolveResidualHeadRotation(
					headCameraWorld,
					controlCameraWorld,
					rotationFrame,
					residualHeadRotation))
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"invalid residual head rotation; "
						"no fallback used.");
					headFrameSuspensionLogged = true;
				}
				return;
			}

			// Game-controlled horizontal yaw remains the unsmoothed base.
			// The small animated head residual is applied next, and the
			// existing mouse pitch stays last and completely unsmoothed.
			zMAT4 cameraWorld =
				controlCameraWorld *
				residualHeadRotation *
				localPitchRotation;
			NeckFrame neckFrame;
			zVEC3 finalCameraPosition;
			if (!ResolveFinalCameraPosition(
					cameraBasePosition,
					cameraWorld,
					controlCameraWorld,
					neckFrame,
					finalCameraPosition))
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"invalid horizontal camera/body forward; "
						"no fallback available.");
					headFrameSuspensionLogged = true;
				}
				return;
			}
			cameraWorld.SetTranslation(finalCameraPosition);

			const float determinant =
				GetBasisDeterminant(cameraWorld);
			if (!IsFiniteMatrix(controlCameraWorld) ||
				!IsFiniteMatrix(residualHeadRotation) ||
				!IsFiniteVector(finalCameraPosition) ||
				!IsFiniteMatrix(cameraWorld) ||
				!std::isfinite(determinant) ||
				std::fabs(determinant) < 0.5f)
			{
				if (!headFrameSuspensionLogged)
				{
					Log(
						"Literal head camera suspended for frame: "
						"invalid final camera transform "
						"(determinant=%.6f); no fallback used.",
						determinant);
					headFrameSuspensionLogged = true;
				}
				return;
			}

			headFrameSuspensionLogged = false;
			hostVob->SetTrafoObjToWorld(cameraWorld);
			++literalFrame;
			LogSmoothingDebug(
				positionFrame,
				neckFrame,
				finalCameraPosition);
			LogRotationDebug(rotationFrame, cameraWorld);

			if (config.showPitchDebug)
			{
				const zVEC3 headPosition =
					headWorld.GetTranslation();
				const zVEC3 cameraPosition =
					cameraWorld.GetTranslation();
				const zVEC3 cameraRight =
					cameraWorld.GetRightVector();
				const zVEC3 cameraUp =
					cameraWorld.GetUpVector();
				const zVEC3 cameraAt =
					cameraWorld.GetAtVector();
				float effectiveFovH = 0.0f;
				float effectiveFovV = 0.0f;
				ReadActiveFov(effectiveFovH, effectiveFovV);
				Log(
					"PITCH_DEBUG frame=%d inputFrame=%d hook=%p "
					"mouseDeltaY=%.5f scale=%.5f "
					"pitchAccumulated=%.5f pitchClamped=%.5f "
					"headPosition=%.3f,%.3f,%.3f "
					"cameraPosition=%.3f,%.3f,%.3f "
					"right=%.5f,%.5f,%.5f "
					"up=%.5f,%.5f,%.5f "
					"at=%.5f,%.5f,%.5f det=%.6f "
					"fov=%.3f/%.3f aspect=%.6f.",
					literalFrame,
					pitchInputFrame,
					hookedDoAIEntry,
					lastMouseDeltaY,
					MouseDegreesPerInputUnit *
						config.mouseSensitivityY *
						(config.invertMouseY ? -1.0f : 1.0f),
					pitchBeforeClamp,
					pitchDegrees,
					headPosition[VX],
					headPosition[VY],
					headPosition[VZ],
					cameraPosition[VX],
					cameraPosition[VY],
					cameraPosition[VZ],
					cameraRight[VX],
					cameraRight[VY],
					cameraRight[VZ],
					cameraUp[VX],
					cameraUp[VY],
					cameraUp[VZ],
					cameraAt[VX],
					cameraAt[VY],
					cameraAt[VZ],
					determinant,
					effectiveFovH,
					effectiveFovV,
					targetAspect);
			}
		}

		void __fastcall Hooked_zCAICamera_DoAI(
			zCAICamera* camera,
			void* ignoredEdx,
			zCVob* hostVob,
			int& state)
		{
			static_cast<DoAIHookFunction>(*doAIHook)(
				camera,
				ignoredEdx,
				hostVob,
				state);
			ApplyLiteralHeadCamera(camera, hostVob);
		}
	}

	inline void Initialize()
	{
		if (initialized)
			return;

		ResolveModuleDirectory();
		Log("zFirtsPerson %s initialization started.", G1FP_VERSION);
		LoadConfiguration();
		ResetPositionSmoothing("plugin initialization");
		compatibleExecutable = VerifyExecutable();
		initialized = true;

		if (compatibleExecutable)
		{
			Log(
				"Compatibility check passed for Gothic I 1.08k_mod; "
				"post-DoAI hook will be installed when the runtime "
				"camera exists.");
			InstallInteractionHook();
			InstallDoAIHookIfReady();
		}
		else
		{
			Log(
				"Plugin remains inert because the executable is "
				"unsupported.");
		}
	}

	inline void Shutdown()
	{
		if (!initialized)
			return;

		requested = false;
		ClearSafeInteraction("plugin shutdown", true);
		Suspend();
		SetReason(BlockReason::NotRequested);
		if (evDrinkHook != nullptr)
		{
			evDrinkHook->Detach();
			delete evDrinkHook;
			evDrinkHook = nullptr;
		}
		consumptionTracker = ConsumptionTracker();
		Log("Separate consumption detour disabled.");
		if (doAIHook != nullptr)
		{
			doAIHook->Detach();
			delete doAIHook;
			doAIHook = nullptr;
			Log(
				"Post-DoAI detour disabled: entry=%p.",
				hookedDoAIEntry);
			hookedDoAIEntry = nullptr;
		}
		Log("zFirtsPerson shutdown completed.");
	}

	inline void Loop()
	{
		if (!initialized)
			Initialize();
		if (!compatibleExecutable)
			return;

		++gameFrame;
		InstallInteractionHook();
		InstallDoAIHookIfReady();
		menu = false;
		TrackPitchOwner();
		if (!loading &&
			!saving &&
			!paused &&
			IsReadable(zinput) &&
			zinput->KeyToggled(config.toggleKey))
		{
			requested = !requested;
			Log(
				"Toggle key pressed: requested=%s.",
				requested ? "on" : "off");
			if (requested && config.resetPitchOnEnable)
				ResetPitch("explicit enable");
			else if (!requested)
			{
				SetReason(BlockReason::NotRequested);
				ClearSafeInteraction("disabled by user", true);
				Suspend();
			}
		}

		UpdateState();
		UpdatePitchInput();
	}

	inline void PreRender()
	{
		// Read-only diagnostic at the callback immediately before the engine
		// render path. Camera pose and FOV are not written here.
		if (config.showPitchDebug && applied)
		{
			float horizontal = 0.0f;
			float vertical = 0.0f;
			if (ReadActiveFov(horizontal, vertical))
			{
				Log(
					"FOV_TRACE phase=before_activate camera=%p "
					"activeCam=%p effective=%.3f/%.3f "
					"requested=%.3f/%.3f aspect=%.6f.",
					activeRenderCamera,
					zCCamera::activeCam,
					horizontal,
					vertical,
					targetFovH,
					targetFovV,
					targetAspect);
			}
		}
	}

	inline void PostRender()
	{
		// Intentionally empty. Camera pose is never written from Game_PostLoop.
	}

	inline void RefreshExternalReason()
	{
		if (!requested)
			SetReason(BlockReason::NotRequested);
		else if (loading)
			SetReason(BlockReason::Loading);
		else if (saving)
			SetReason(BlockReason::Saving);
		else if (paused)
			SetReason(BlockReason::Paused);
		else if (menu)
			SetReason(BlockReason::Menu);
	}

	inline void MenuLoop()
	{
		menu = true;
		RefreshExternalReason();
		ClearSafeInteraction("menu", true);
		Suspend();
	}

	inline void SaveBegin()
	{
		saving = true;
		RefreshExternalReason();
		ClearSafeInteraction("saving", true);
		Suspend();
	}

	inline void SaveEnd()
	{
		saving = false;
	}

	inline void LoadBegin()
	{
		loading = true;
		RefreshExternalReason();
		ClearSafeInteraction(
			"loading or changing level",
			true);
		consumptionTracker = ConsumptionTracker();
		Suspend();
		ResetPositionSmoothing("new game, save load or level change");
		ResetPitch("new game, save load or level change");
		pitchOwner = nullptr;
		cachedModel = nullptr;
		cachedHeadNode = nullptr;
	}

	inline void LoadEnd()
	{
		loading = false;
	}

	inline void Pause()
	{
		paused = true;
		RefreshExternalReason();
		ClearSafeInteraction("paused", true);
		Suspend();
	}

	inline void Unpause()
	{
		paused = false;
	}

	inline void ReloadConfiguration()
	{
		if (!initialized)
			return;

		const bool wasApplied = applied;
		ClearSafeInteraction("configuration reload", true);
		if (wasApplied)
			Suspend();
		LoadConfiguration();
		Log("Configuration reloaded by Game_ApplyOptions.");
	}
}
} // namespace Gothic_I_Classic

namespace GOTHIC_ENGINE {
static bool g_firstPersonPluginEnabled = true;
int Change_FirstPersonPluginEnabled(zCOptionEntry& entry)
{
    const bool enabled = entry.varValueTemp.ToInt32() != 0;
    if (g_firstPersonPluginEnabled && !enabled) FirstPerson::Shutdown();
    g_firstPersonPluginEnabled = enabled;
    return 0;
}
void Game_Entry() {}
void Game_Init()
{
    if (zoptions) {
        zoptions->InsertChangeHandler("zFirtsPerson", "Enabled", Change_FirstPersonPluginEnabled);
        g_firstPersonPluginEnabled = zoptions->ReadInt("zFirtsPerson", "Enabled", 1) != 0;
    }
    if (g_firstPersonPluginEnabled) FirstPerson::Initialize();
}
void Game_Exit() { FirstPerson::Shutdown(); }
void Game_PreLoop() { if (g_firstPersonPluginEnabled) FirstPerson::PreRender(); }
void Game_Loop() { if (g_firstPersonPluginEnabled) FirstPerson::Loop(); }
void Game_PostLoop() { if (g_firstPersonPluginEnabled) FirstPerson::PostRender(); }
void Game_MenuLoop() { if (g_firstPersonPluginEnabled) FirstPerson::MenuLoop(); }
TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;
void Game_SaveBegin() { if (g_firstPersonPluginEnabled) FirstPerson::SaveBegin(); }
void Game_SaveEnd() { if (g_firstPersonPluginEnabled) FirstPerson::SaveEnd(); }
void LoadBegin() { if (g_firstPersonPluginEnabled) FirstPerson::LoadBegin(); }
void LoadEnd() { if (g_firstPersonPluginEnabled) FirstPerson::LoadEnd(); }
void Game_LoadBegin_NewGame() { LoadBegin(); }
void Game_LoadEnd_NewGame() { LoadEnd(); }
void Game_LoadBegin_SaveGame() { LoadBegin(); }
void Game_LoadEnd_SaveGame() { LoadEnd(); }
void Game_LoadBegin_ChangeLevel() { LoadBegin(); }
void Game_LoadEnd_ChangeLevel() { LoadEnd(); }
void Game_LoadBegin_Trigger() { LoadBegin(); }
void Game_LoadEnd_Trigger() { LoadEnd(); }
void Game_Pause() { if (g_firstPersonPluginEnabled) FirstPerson::Pause(); }
void Game_Unpause() { if (g_firstPersonPluginEnabled) FirstPerson::Unpause(); }
void Game_DefineExternals() {}
void Game_ApplyOptions() { if (g_firstPersonPluginEnabled) FirstPerson::ReloadConfiguration(); }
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
