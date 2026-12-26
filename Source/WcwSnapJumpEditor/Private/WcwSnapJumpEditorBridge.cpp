// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#include "WcwSnapJumpEditorBridge.h"
#include "WcwSnapJumpEditorSettings.h"
#include "WcwSnapJumpLibrary.h"
#include "WcwSnapJumpModule.h"
#include "WcwSnapJumpSettings.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "FileHelpers.h"
#include "LevelEditorViewport.h"
#include "Engine/DataTable.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SWindow.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace WcwSnapJumpBridgeInternal
{
	static int32 HexNib(TCHAR C)
	{
		if (C >= TEXT('0') && C <= TEXT('9'))
		{
			return static_cast<int32>(C - TEXT('0'));
		}
		if (C >= TEXT('a') && C <= TEXT('f'))
		{
			return 10 + static_cast<int32>(C - TEXT('a'));
		}
		if (C >= TEXT('A') && C <= TEXT('F'))
		{
			return 10 + static_cast<int32>(C - TEXT('A'));
		}
		return INDEX_NONE;
	}

	static FString UrlDecodeUtf8(const FString& InEncoded)
	{
		TArray<uint8> Utf8Bytes;
		Utf8Bytes.Reserve(InEncoded.Len());

		for (int32 i = 0; i < InEncoded.Len(); ++i)
		{
			const TCHAR Ch = InEncoded[i];
			if (Ch == TEXT('+'))
			{
				Utf8Bytes.Add(static_cast<uint8>(' '));
			}
			else if (Ch == TEXT('%') && (i + 2) < InEncoded.Len())
			{
				const int32 Hi = HexNib(InEncoded[i + 1]);
				const int32 Lo = HexNib(InEncoded[i + 2]);
				if (Hi != INDEX_NONE && Lo != INDEX_NONE)
				{
					Utf8Bytes.Add(static_cast<uint8>((Hi << 4) | Lo));
					i += 2;
				}
				else
				{
					Utf8Bytes.Add(static_cast<uint8>(Ch & 0x7F));
				}
			}
			else if (Ch < 128)
			{
				Utf8Bytes.Add(static_cast<uint8>(Ch));
			}
			else
			{
				FTCHARToUTF8 Single(&Ch, 1);
				Utf8Bytes.Append(reinterpret_cast<const uint8*>(Single.Get()), Single.Length());
			}
		}

		Utf8Bytes.Add(0);
		return FString(UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Utf8Bytes.GetData())));
	}

	static void ParseQueryParams(const FString& InQuery, TMap<FString, FString>& OutParams)
	{
		OutParams.Reset();
		TArray<FString> Pairs;
		InQuery.ParseIntoArray(Pairs, TEXT("&"), true);
		for (const FString& Pair : Pairs)
		{
			FString RawKey;
			FString RawVal;
			if (Pair.Split(TEXT("="), &RawKey, &RawVal))
			{
				OutParams.Add(UrlDecodeUtf8(RawKey).TrimStartAndEnd(), UrlDecodeUtf8(RawVal));
			}
			else
			{
				OutParams.Add(UrlDecodeUtf8(Pair).TrimStartAndEnd(), FString());
			}
		}
	}

	static FString SanitizeJsonpCallback(const FString& InCallback)
	{
		const FString Trimmed = InCallback.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || Trimmed.Len() > 64)
		{
			return FString();
		}

		for (int32 i = 0; i < Trimmed.Len(); ++i)
		{
			const TCHAR C = Trimmed[i];
			const bool bAllowed =
				(C >= TEXT('A') && C <= TEXT('Z')) ||
				(C >= TEXT('a') && C <= TEXT('z')) ||
				(C >= TEXT('0') && C <= TEXT('9')) ||
				C == TEXT('_') || C == TEXT('$') || C == TEXT('.');
			if (!bAllowed)
			{
				return FString();
			}
		}
		return Trimmed;
	}

	static FString EscapeJsonString(const FString& InStr)
	{
		FString Out;
		Out.Reserve(InStr.Len() + 8);
		for (int32 i = 0; i < InStr.Len(); ++i)
		{
			const uint32 Code = static_cast<uint32>(static_cast<uint16>(InStr[i]));
			switch (Code)
			{
			case '\\': Out += TEXT("\\\\"); break;
			case '"':  Out += TEXT("\\\""); break;
			case '\b': Out += TEXT("\\b"); break;
			case '\f': Out += TEXT("\\f"); break;
			case '\n': Out += TEXT("\\n"); break;
			case '\r': Out += TEXT("\\r"); break;
			case '\t': Out += TEXT("\\t"); break;
			case '<':  Out += TEXT("\\u003c"); break;
			case '>':  Out += TEXT("\\u003e"); break;
			case '&':  Out += TEXT("\\u0026"); break;
			case 0x2028: Out += TEXT("\\u2028"); break;
			case 0x2029: Out += TEXT("\\u2029"); break;
			default:
				if (Code < 0x20)
				{
					Out += FString::Printf(TEXT("\\u%04x"), Code);
				}
				else
				{
					Out.AppendChar(static_cast<TCHAR>(Code));
				}
				break;
			}
		}
		return Out;
	}

	static const TCHAR* RouteToToken(EWcwSnapJumpBridgeRoute Route)
	{
		switch (Route)
		{
		case EWcwSnapJumpBridgeRoute::QueuedPie:        return TEXT("queued_pie");
		case EWcwSnapJumpBridgeRoute::QueuedEditor:     return TEXT("queued_editor");
		case EWcwSnapJumpBridgeRoute::RequiresPie:      return TEXT("requires_pie");
		case EWcwSnapJumpBridgeRoute::ProjectMismatch:  return TEXT("project_mismatch");
		case EWcwSnapJumpBridgeRoute::SnapshotNotFound: return TEXT("not_found");
		case EWcwSnapJumpBridgeRoute::CancelledByUser:  return TEXT("cancelled");
		default:                                        return TEXT("requires_pie");
		}
	}

	static bool IsTargetSameOrSublevelOfEditorWorld(UWorld* EditorWorld, const FString& NormTargetLevel, bool bTreatSublevelAsSameWorld)
	{
		if (!EditorWorld || NormTargetLevel.IsEmpty())
		{
			return false;
		}

		FString NormCurrentPersistent;
		if (EditorWorld->PersistentLevel && EditorWorld->PersistentLevel->GetOutermost())
		{
			NormCurrentPersistent = UWcwSnapJumpLibrary::NormalizeLevelPackagePath(
				EditorWorld->PersistentLevel->GetOutermost()->GetName());
		}

		if (!NormCurrentPersistent.IsEmpty())
		{
			if (NormTargetLevel.StartsWith(TEXT("/")))
			{
				if (NormCurrentPersistent.Equals(NormTargetLevel, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
			else if (FPackageName::GetShortName(NormCurrentPersistent).Equals(NormTargetLevel, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}

		if (bTreatSublevelAsSameWorld)
		{
			for (const ULevelStreaming* StreamingLevel : EditorWorld->GetStreamingLevels())
			{
				if (StreamingLevel && UWcwSnapJumpLibrary::DoesStreamingLevelMatchPackage(StreamingLevel, NormTargetLevel))
				{
					return true;
				}
			}
		}

		return false;
	}

	static void ShowEditorBridgeToast(const FString& InMessage, bool bIsWarning)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		FNotificationInfo Info(FText::FromString(InMessage));
		Info.ExpireDuration = 3.5f;
		Info.bFireAndForget = true;
		Info.bUseLargeFont = false;
		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(bIsWarning ? SNotificationItem::CS_Pending : SNotificationItem::CS_Success);
		}
	}
}

FWcwSnapJumpEditorBridge::FWcwSnapJumpEditorBridge() = default;

FWcwSnapJumpEditorBridge::~FWcwSnapJumpEditorBridge()
{
	Shutdown();
}

void FWcwSnapJumpEditorBridge::Startup()
{
	if (ListenSocket != nullptr)
	{
		return;
	}

	if (!GIsEditor || IsRunningCommandlet())
	{
		return;
	}

	const UWcwSnapJumpEditorSettings* Settings = GetDefault<UWcwSnapJumpEditorSettings>();
	if (Settings && !Settings->bEnableEditorJumpBridge)
	{
		return;
	}

	const int32 PortStart = Settings ? FMath::Clamp(Settings->BridgePortRangeStart, 1024, 65535) : 48741;
	const int32 PortEnd = Settings ? FMath::Clamp(FMath::Max(Settings->BridgePortRangeEnd, PortStart), 1024, 65535) : 48755;

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SocketSubsystem)
	{
		return;
	}

	TSharedRef<FInternetAddr> LoopbackAddr = SocketSubsystem->CreateInternetAddr();
	LoopbackAddr->SetLoopbackAddress();

	for (int32 CandidatePort = PortStart; CandidatePort <= PortEnd; ++CandidatePort)
	{
		FSocket* CandidateSocket = SocketSubsystem->CreateSocket(
			NAME_Stream,
			TEXT("WcwSnapJumpEditorBridgeListen"),
			LoopbackAddr->GetProtocolType());
		if (!CandidateSocket)
		{
			continue;
		}

		CandidateSocket->SetReuseAddr(false);
		CandidateSocket->SetNonBlocking(true);
		LoopbackAddr->SetPort(CandidatePort);

		if (CandidateSocket->Bind(*LoopbackAddr) && CandidateSocket->Listen(8))
		{
			ListenSocket = CandidateSocket;
			BoundPort = CandidatePort;
			break;
		}

		CandidateSocket->Close();
		SocketSubsystem->DestroySocket(CandidateSocket);
	}

	if (!ListenSocket)
	{
		UE_LOG(LogWcwSnapJump, Warning, TEXT("WcwSnapJumpEditorBridge could not bind to 127.0.0.1 ports %d..%d."), PortStart, PortEnd);
		return;
	}

	PreExitHandle = FCoreDelegates::OnPreExit.AddRaw(this, &FWcwSnapJumpEditorBridge::HandleOnPreExit);
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FWcwSnapJumpEditorBridge::TickBridge),
		0.02f);

	UE_LOG(LogWcwSnapJump, Log, TEXT("WcwSnapJumpEditorBridge listening on 127.0.0.1:%d (Project: %s)"),
		BoundPort, FApp::GetProjectName());
}

void FWcwSnapJumpEditorBridge::Shutdown()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	if (PreExitHandle.IsValid())
	{
		FCoreDelegates::OnPreExit.Remove(PreExitHandle);
		PreExitHandle.Reset();
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	for (FPendingReadClient& Client : ActiveClients)
	{
		if (Client.Socket)
		{
			Client.Socket->Close();
			if (SocketSubsystem)
			{
				SocketSubsystem->DestroySocket(Client.Socket);
			}
			Client.Socket = nullptr;
		}
	}
	ActiveClients.Reset();

	for (FDrainingCloseSocket& Draining : ClosingSockets)
	{
		if (Draining.Socket)
		{
			Draining.Socket->Close();
			if (SocketSubsystem)
			{
				SocketSubsystem->DestroySocket(Draining.Socket);
			}
			Draining.Socket = nullptr;
		}
	}
	ClosingSockets.Reset();

	if (ListenSocket)
	{
		ListenSocket->Close();
		if (SocketSubsystem)
		{
			SocketSubsystem->DestroySocket(ListenSocket);
		}
		ListenSocket = nullptr;
	}

	BoundPort = 0;
	PendingJump.bValid = false;
	CachedSnapshotsById.Reset();
}

void FWcwSnapJumpEditorBridge::HandleOnPreExit()
{
	Shutdown();
}

void FWcwSnapJumpEditorBridge::SetCustomEditorViewportJumpDelegate(FWcwSnapJumpCustomEditorJumpDelegate InDelegate)
{
	CustomEditorViewportJumpDelegate = InDelegate;
}

void FWcwSnapJumpEditorBridge::InvalidateSnapshotCache()
{
	LastCacheRefreshSeconds = -1000.0;
}

FString FWcwSnapJumpEditorBridge::MakeCanonicalSnapshotId(const FWcwSnapJumpData& SnapData, int32 FallbackIndex)
{
	if (!SnapData.SourceFilePath.IsEmpty())
	{
		const FString Base = FPaths::GetBaseFilename(SnapData.SourceFilePath).TrimStartAndEnd();
		if (!Base.IsEmpty())
		{
			return Base;
		}
	}

	FString CleanTag = SnapData.CaptureTag.TrimStartAndEnd();
	if (CleanTag.IsEmpty())
	{
		CleanTag = TEXT("Snap");
	}

	FString Safe;
	Safe.Reserve(CleanTag.Len() + 16);
	for (int32 i = 0; i < CleanTag.Len(); ++i)
	{
		const TCHAR C = CleanTag[i];
		if (FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('-'))
		{
			Safe.AppendChar(C);
		}
		else
		{
			Safe.AppendChar(TEXT('_'));
		}
	}
	return FString::Printf(TEXT("%s_%04d"), *Safe, FallbackIndex);
}

EWcwSnapJumpBridgeRoute FWcwSnapJumpEditorBridge::EvaluateJumpRoute(
	const FWcwSnapJumpData& SnapData,
	const FWcwSnapJumpCustomEditorJumpDelegate* OptionalCustomDelegate,
	bool& bOutNeedsCrossMapLoad,
	FString& OutMessage)
{
	bOutNeedsCrossMapLoad = false;
	OutMessage.Reset();

	if (!GEditor)
	{
		OutMessage = TEXT("Unreal Editor instance is not ready.");
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	// 1. Active PIE World takes top priority so full runtime UWcwSnapJumpHandler logic (custom stage loaders, quest flags, streaming waits) runs.
	if (GEditor->PlayWorld != nullptr)
	{
		OutMessage = TEXT("Jumping in active PIE session via UWcwSnapJumpSubsystem.");
		return EWcwSnapJumpBridgeRoute::QueuedPie;
	}

	// 2. Optional Title Editor-module custom non-PIE delegate.
	if (OptionalCustomDelegate && OptionalCustomDelegate->IsBound())
	{
		OutMessage = TEXT("Jumping in Editor viewport via Title custom Editor jump delegate.");
		return EWcwSnapJumpBridgeRoute::QueuedEditor;
	}

	// 3. Query runtime UWcwSnapJumpHandler::CanExecuteEditorViewportJump (allows Title to forbid non-PIE .umap loads for custom stage shells).
	FString HandlerRejectReason;
	if (!UWcwSnapJumpLibrary::CanExecuteEditorViewportJump(SnapData, HandlerRejectReason))
	{
		OutMessage = HandlerRejectReason.IsEmpty()
			? TEXT("This snapshot requires an active PIE session (custom Title stage loader).")
			: HandlerRejectReason;
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	const FString RawTargetLevel = !SnapData.LevelPackageName.IsEmpty()
		? SnapData.LevelPackageName
		: SnapData.LevelName;
	const FString NormTargetLevel = UWcwSnapJumpLibrary::NormalizeLevelPackagePath(RawTargetLevel);
	if (NormTargetLevel.IsEmpty() || UWcwSnapJumpLibrary::IsTransientStreamingLevelPackage(NormTargetLevel))
	{
		OutMessage = TEXT("Snapshot level path is transient or empty; start PIE to jump.");
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	const UWcwSnapJumpSettings* RuntimeSettings = GetDefault<UWcwSnapJumpSettings>();
	const bool bTreatSublevelAsSame = !RuntimeSettings || RuntimeSettings->bTreatRegisteredStreamLevelAsSameWorld;

	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
	if (WcwSnapJumpBridgeInternal::IsTargetSameOrSublevelOfEditorWorld(EditorWorld, NormTargetLevel, bTreatSublevelAsSame))
	{
		bOutNeedsCrossMapLoad = false;
		OutMessage = TEXT("Moving Editor viewport camera in current level.");
		return EWcwSnapJumpBridgeRoute::QueuedEditor;
	}

	const UWcwSnapJumpEditorSettings* EditorSettings = GetDefault<UWcwSnapJumpEditorSettings>();
	if (EditorSettings && !EditorSettings->bAllowCrossMapLoadInNonPieEditor)
	{
		OutMessage = TEXT("Cross-map loading in non-PIE Editor is disabled in settings; open the target map or start PIE.");
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	if (!NormTargetLevel.StartsWith(TEXT("/")) || !FPackageName::DoesPackageExist(NormTargetLevel))
	{
		OutMessage = FString::Printf(
			TEXT("Level '%s' is not a directly openable .umap asset on disk; start PIE to jump via Title loader."),
			*NormTargetLevel);
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	bOutNeedsCrossMapLoad = true;
	OutMessage = FString::Printf(TEXT("Opening map '%s' and moving Editor viewport camera."), *NormTargetLevel);
	return EWcwSnapJumpBridgeRoute::QueuedEditor;
}

EWcwSnapJumpBridgeRoute FWcwSnapJumpEditorBridge::ExecuteEditorOrPieJump(
	const FWcwSnapJumpData& SnapData,
	const FWcwSnapJumpCustomEditorJumpDelegate* OptionalCustomDelegate,
	bool bBringEditorToFront,
	FString& OutMessage)
{
	bool bNeedsCrossMapLoad = false;
	const EWcwSnapJumpBridgeRoute Route = EvaluateJumpRoute(SnapData, OptionalCustomDelegate, bNeedsCrossMapLoad, OutMessage);
	if (Route != EWcwSnapJumpBridgeRoute::QueuedPie && Route != EWcwSnapJumpBridgeRoute::QueuedEditor)
	{
		return Route;
	}

	if (bBringEditorToFront && FSlateApplication::IsInitialized())
	{
		TSharedPtr<SWindow> TopWin = FSlateApplication::Get().GetActiveTopLevelRegularWindow();
		if (!TopWin.IsValid())
		{
			const TArray<TSharedRef<SWindow>> AllWindows = FSlateApplication::Get().GetTopLevelWindows();
			for (const TSharedRef<SWindow>& Candidate : AllWindows)
			{
				if (Candidate->IsRegularWindow())
				{
					TopWin = Candidate;
					break;
				}
			}
		}
		if (TopWin.IsValid())
		{
			if (TopWin->IsWindowMinimized())
			{
				TopWin->Restore();
			}
			TopWin->BringToFront(true);
		}
	}

	// Route 1: Active PIE session
	if (GEditor && GEditor->PlayWorld)
	{
		UWcwSnapJumpLibrary::JumpToSnapData(GEditor->PlayWorld, SnapData, true, true);
		return EWcwSnapJumpBridgeRoute::QueuedPie;
	}

	if (!GEditor)
	{
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	// Route 2a: Custom Editor-module jump delegate
	if (OptionalCustomDelegate && OptionalCustomDelegate->IsBound())
	{
		FString CustomErr;
		if (OptionalCustomDelegate->Execute(SnapData, CustomErr))
		{
			return EWcwSnapJumpBridgeRoute::QueuedEditor;
		}
		OutMessage = CustomErr.IsEmpty() ? TEXT("Custom Editor viewport jump delegate returned false.") : CustomErr;
		return EWcwSnapJumpBridgeRoute::RequiresPie;
	}

	// Route 2b: Cross-map .umap load in non-PIE Editor (with unsaved-changes protection)
	if (bNeedsCrossMapLoad)
	{
		const FString NormTargetPkg = UWcwSnapJumpLibrary::NormalizeLevelPackagePath(
			!SnapData.LevelPackageName.IsEmpty() ? SnapData.LevelPackageName : SnapData.LevelName);

		const bool bProceedAfterSavePrompt = FEditorFileUtils::SaveDirtyPackages(
			/*bPromptUserToSave=*/true,
			/*bSaveMapPackages=*/true,
			/*bSaveContentPackages=*/false);
		if (!bProceedAfterSavePrompt)
		{
			OutMessage = TEXT("Map switch cancelled at Save Dirty Packages prompt.");
			return EWcwSnapJumpBridgeRoute::CancelledByUser;
		}

		const FString MapFilename = FPackageName::LongPackageNameToFilename(
			NormTargetPkg,
			FPackageName::GetMapPackageExtension());
		if (MapFilename.IsEmpty())
		{
			OutMessage = FString::Printf(TEXT("Could not resolve map filename for '%s'."), *NormTargetPkg);
			return EWcwSnapJumpBridgeRoute::RequiresPie;
		}

		FEditorFileUtils::LoadMap(MapFilename, /*LoadAsTemplate=*/false, /*bShowProgress=*/true);
	}

	// Restore StreamLevel visibility in EditorWorld without dirtying map packages
	const UWcwSnapJumpSettings* Settings = GetDefault<UWcwSnapJumpSettings>();
	if (Settings && Settings->bAutoRestoreStreamingLevels && Settings->bAutoShowStreamingLevelsInEditorJump)
	{
		if (UWorld* EditorWorld = GEditor->GetEditorWorldContext().World())
		{
			TArray<FString> TargetPackages = SnapData.LoadedStreamingLevels;
			if (!SnapData.LevelPackageName.IsEmpty())
			{
				TargetPackages.AddUnique(SnapData.LevelPackageName);
			}
			else if (!SnapData.LevelName.IsEmpty())
			{
				TargetPackages.AddUnique(SnapData.LevelName);
			}

			TArray<ULevel*> LevelsToShow;
			TArray<bool> VisibilityFlags;
			for (ULevelStreaming* StreamingLevel : EditorWorld->GetStreamingLevels())
			{
				ULevel* LoadedSubLevel = StreamingLevel ? StreamingLevel->GetLoadedLevel() : nullptr;
				if (!LoadedSubLevel || LoadedSubLevel->bIsVisible)
				{
					continue;
				}
				for (const FString& TargetPkg : TargetPackages)
				{
					if (UWcwSnapJumpLibrary::DoesStreamingLevelMatchPackage(StreamingLevel, TargetPkg))
					{
						LevelsToShow.Add(LoadedSubLevel);
						VisibilityFlags.Add(true);
						break;
					}
				}
			}

			if (LevelsToShow.Num() > 0)
			{
				UEditorLevelUtils::SetLevelsVisibility(
					LevelsToShow,
					VisibilityFlags,
					true,
					ELevelVisibilityDirtyMode::DontModify);
			}
		}
	}

	// Move active Perspective viewport camera (location, rotation, and FOV)
	FLevelEditorViewportClient* TargetViewport = nullptr;
	for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
	{
		if (LevelVC && LevelVC->IsPerspective())
		{
			TargetViewport = LevelVC;
			if (GCurrentLevelEditingViewportClient == LevelVC)
			{
				break;
			}
		}
	}

	if (TargetViewport)
	{
		const FVector TargetPos = !SnapData.CameraLocation.IsNearlyZero()
			? SnapData.CameraLocation
			: SnapData.CharacterLocation;
		const FRotator TargetRot = !SnapData.CameraRotation.IsNearlyZero()
			? SnapData.CameraRotation
			: SnapData.CharacterRotation;

		TargetViewport->SetViewLocation(TargetPos);
		TargetViewport->SetViewRotation(TargetRot);
		if (SnapData.CameraFOV >= 5.0f && SnapData.CameraFOV <= 175.0f)
		{
			TargetViewport->ViewFOV = SnapData.CameraFOV;
		}
		TargetViewport->Invalidate();
	}

	return EWcwSnapJumpBridgeRoute::QueuedEditor;
}

bool FWcwSnapJumpEditorBridge::TickBridge(float DeltaTime)
{
	if (!ListenSocket)
	{
		return false;
	}

	// 1. Execute any deferred jump queued on the previous tick (after HTTP 200 OK was already sent to the browser).
	if (PendingJump.bValid)
	{
		const FWcwSnapJumpData JumpCopy = PendingJump.SnapData;
		PendingJump.bValid = false;

		FString ExecMessage;
		const EWcwSnapJumpBridgeRoute ExecResult = ExecuteEditorOrPieJump(
			JumpCopy,
			&CustomEditorViewportJumpDelegate,
			/*bBringEditorToFront=*/true,
			ExecMessage);

		if (ExecResult == EWcwSnapJumpBridgeRoute::QueuedPie || ExecResult == EWcwSnapJumpBridgeRoute::QueuedEditor)
		{
			WcwSnapJumpBridgeInternal::ShowEditorBridgeToast(
				FString::Printf(TEXT("WcwSnapJump: Jumped to '%s' (%s)"), *JumpCopy.CaptureTag, *JumpCopy.LevelName),
				/*bIsWarning=*/false);
		}
		else if (ExecResult != EWcwSnapJumpBridgeRoute::CancelledByUser && !ExecMessage.IsEmpty())
		{
			WcwSnapJumpBridgeInternal::ShowEditorBridgeToast(ExecMessage, /*bIsWarning=*/true);
		}
	}

	const double NowSeconds = FPlatformTime::Seconds();
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	// 2. Drain and gracefully close completed response sockets after 0.20s to avoid Winsock TCP RST truncation.
	for (int32 i = ClosingSockets.Num() - 1; i >= 0; --i)
	{
		FDrainingCloseSocket& Entry = ClosingSockets[i];
		if (!Entry.Socket)
		{
			ClosingSockets.RemoveAtSwap(i);
			continue;
		}

		uint8 DrainBuf[512];
		uint32 PendingSize = 0;
		while (Entry.Socket->HasPendingData(PendingSize) && PendingSize > 0)
		{
			int32 BytesRead = 0;
			if (!Entry.Socket->Recv(DrainBuf, sizeof(DrainBuf), BytesRead) || BytesRead <= 0)
			{
				break;
			}
		}

		if (NowSeconds >= Entry.CloseAtSeconds)
		{
			Entry.Socket->Close();
			if (SocketSubsystem)
			{
				SocketSubsystem->DestroySocket(Entry.Socket);
			}
			ClosingSockets.RemoveAtSwap(i);
		}
	}

	// 3. Accept new incoming connections (bounded per tick).
	bool bHasPendingConn = false;
	int32 AcceptedThisTick = 0;
	while (AcceptedThisTick < 8 && ListenSocket->HasPendingConnection(bHasPendingConn) && bHasPendingConn)
	{
		FSocket* Client = ListenSocket->Accept(TEXT("WcwSnapJumpBridgeClient"));
		++AcceptedThisTick;
		if (!Client)
		{
			break;
		}

		Client->SetNonBlocking(true);
		FPendingReadClient NewClient;
		NewClient.Socket = Client;
		NewClient.AcceptedAtSeconds = NowSeconds;
		ActiveClients.Add(MoveTemp(NewClient));
	}

	// 4. Poll active client sockets until the first HTTP request line arrives (or 0.6s timeout).
	for (int32 i = ActiveClients.Num() - 1; i >= 0; --i)
	{
		FPendingReadClient& Client = ActiveClients[i];
		if (!Client.Socket)
		{
			ActiveClients.RemoveAtSwap(i);
			continue;
		}

		uint8 RecvBuf[2048];
		uint32 PendingBytes = 0;
		while (Client.Socket->HasPendingData(PendingBytes) && PendingBytes > 0 && Client.Buffer.Num() < 8192)
		{
			int32 BytesRead = 0;
			if (!Client.Socket->Recv(RecvBuf, sizeof(RecvBuf), BytesRead) || BytesRead <= 0)
			{
				break;
			}
			Client.Buffer.Append(RecvBuf, BytesRead);
		}

		bool bHasCompleteLine = false;
		for (int32 b = 0; b + 1 < Client.Buffer.Num(); ++b)
		{
			if (Client.Buffer[b] == '\r' && Client.Buffer[b + 1] == '\n')
			{
				bHasCompleteLine = true;
				break;
			}
			if (Client.Buffer[b] == '\n')
			{
				bHasCompleteLine = true;
				break;
			}
		}

		if (bHasCompleteLine)
		{
			Client.Buffer.Add(0);
			const FString RequestStr(UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Client.Buffer.GetData())));
			FSocket* HandledSocket = Client.Socket;
			ActiveClients.RemoveAtSwap(i);
			ProcessHttpRequest(HandledSocket, RequestStr);
			continue;
		}

		if ((NowSeconds - Client.AcceptedAtSeconds) > 0.60)
		{
			Client.Socket->Close();
			if (SocketSubsystem)
			{
				SocketSubsystem->DestroySocket(Client.Socket);
			}
			ActiveClients.RemoveAtSwap(i);
		}
	}

	return true;
}

void FWcwSnapJumpEditorBridge::RefreshSnapshotCacheIfNeeded(bool bForce)
{
	const double NowSeconds = FPlatformTime::Seconds();
	if (!bForce && (NowSeconds - LastCacheRefreshSeconds) < 1.50 && CachedSnapshotsById.Num() > 0)
	{
		return;
	}

	LastCacheRefreshSeconds = NowSeconds;
	CachedSnapshotsById.Reset();

	const TArray<FWcwSnapJumpData> DiskSnaps = UWcwSnapJumpLibrary::ScanSnapDirectory();
	for (int32 i = 0; i < DiskSnaps.Num(); ++i)
	{
		const FWcwSnapJumpData& Snap = DiskSnaps[i];
		const FString CanonicalId = MakeCanonicalSnapshotId(Snap, i);
		CachedSnapshotsById.Add(CanonicalId.ToLower(), Snap);

		if (!Snap.SourceFilePath.IsEmpty())
		{
			const FString CleanFile = FPaths::GetCleanFilename(Snap.SourceFilePath).ToLower();
			if (!CleanFile.IsEmpty())
			{
				CachedSnapshotsById.FindOrAdd(CleanFile) = Snap;
			}
		}
	}

	// Also index rows from DefaultSnapJumpDataTable so DataTable-only snapshots remain jumpable even ifSaved/ screenshots were cleared.
	if (const UWcwSnapJumpSettings* Settings = GetDefault<UWcwSnapJumpSettings>())
	{
		if (Settings->DefaultSnapJumpDataTable.IsValid())
		{
			if (UDataTable* DT = Cast<UDataTable>(Settings->DefaultSnapJumpDataTable.ResolveObject()))
			{
				const TArray<FWcwSnapJumpTableRow> Rows = UWcwSnapJumpLibrary::GetResolvedRowsFromDataTable(DT);
				for (int32 i = 0; i < Rows.Num(); ++i)
				{
					const FString RowId = MakeCanonicalSnapshotId(Rows[i].CachedSnapData, i).ToLower();
					if (!CachedSnapshotsById.Contains(RowId))
					{
						CachedSnapshotsById.Add(RowId, Rows[i].CachedSnapData);
					}
				}
			}
		}
	}
}

const FWcwSnapJumpData* FWcwSnapJumpEditorBridge::FindWhitelistedSnapshot(const FString& InSnapId)
{
	FString LookupKey = InSnapId.TrimStartAndEnd();
	LookupKey.TrimQuotesInline();
	if (LookupKey.IsEmpty() || LookupKey.Contains(TEXT("..")) || LookupKey.Contains(TEXT("/")) || LookupKey.Contains(TEXT("\\")))
	{
		return nullptr;
	}

	RefreshSnapshotCacheIfNeeded(false);
	const FString LowerKey = LookupKey.ToLower();
	if (const FWcwSnapJumpData* Found = CachedSnapshotsById.Find(LowerKey))
	{
		return Found;
	}

	const FString BaseLower = FPaths::GetBaseFilename(LowerKey);
	if (const FWcwSnapJumpData* FoundBase = CachedSnapshotsById.Find(BaseLower))
	{
		return FoundBase;
	}

	// Force one fresh disk rescan in case a new screenshot was just captured seconds ago.
	RefreshSnapshotCacheIfNeeded(true);
	if (const FWcwSnapJumpData* FoundAfterRefresh = CachedSnapshotsById.Find(LowerKey))
	{
		return FoundAfterRefresh;
	}
	return CachedSnapshotsById.Find(BaseLower);
}

void FWcwSnapJumpEditorBridge::ProcessHttpRequest(FSocket* ClientSocket, const FString& RawRequestText)
{
	if (!ClientSocket)
	{
		return;
	}

	FString FirstLine = RawRequestText;
	int32 NewlineIdx = INDEX_NONE;
	if (FirstLine.FindChar(TEXT('\n'), NewlineIdx))
	{
		FirstLine = FirstLine.Left(NewlineIdx).TrimEnd();
	}

	TArray<FString> Tokens;
	FirstLine.ParseIntoArrayWS(Tokens);
	if (Tokens.Num() < 2)
	{
		SendHttpResponseAndScheduleDrain(ClientSocket, TEXT("{\"ok\":false,\"error\":\"bad_request\"}"), FString());
		return;
	}

	const FString Method = Tokens[0].ToUpper();
	if (Method == TEXT("OPTIONS"))
	{
		SendHttpResponseAndScheduleDrain(ClientSocket, TEXT("{}"), FString());
		return;
	}

	FString PathPart = Tokens[1];
	FString QueryPart;
	PathPart.Split(TEXT("?"), &PathPart, &QueryPart);

	TMap<FString, FString> Params;
	WcwSnapJumpBridgeInternal::ParseQueryParams(QueryPart, Params);

	const FString Callback = WcwSnapJumpBridgeInternal::SanitizeJsonpCallback(Params.FindRef(TEXT("cb")));
	const FString RequestedProject = Params.FindRef(TEXT("project")).TrimStartAndEnd();
	const FString ActiveProject = FApp::GetProjectName();
	const bool bIsPie = (GEditor && GEditor->PlayWorld != nullptr);

	FString CurrentLevelShort;
	if (GEditor)
	{
		UWorld* ActiveWorld = GEditor->PlayWorld ? GEditor->PlayWorld.Get() : GEditor->GetEditorWorldContext().World();
		if (ActiveWorld && ActiveWorld->PersistentLevel && ActiveWorld->PersistentLevel->GetOutermost())
		{
			CurrentLevelShort = FPackageName::GetShortName(
				UWcwSnapJumpLibrary::NormalizeLevelPackagePath(ActiveWorld->PersistentLevel->GetOutermost()->GetName()));
		}
	}

	if (PathPart.Equals(TEXT("/status"), ESearchCase::IgnoreCase) || PathPart.Equals(TEXT("/ping"), ESearchCase::IgnoreCase))
	{
		const bool bProjectMatch = RequestedProject.IsEmpty() || RequestedProject.Equals(ActiveProject, ESearchCase::IgnoreCase);
		const FString Json = FString::Printf(
			TEXT("{\"ok\":%s,\"project\":\"%s\",\"projectMatch\":%s,\"port\":%d,\"pie\":%s,\"currentLevel\":\"%s\",\"version\":\"0.3.0-beta\"}"),
			bProjectMatch ? TEXT("true") : TEXT("false"),
			*WcwSnapJumpBridgeInternal::EscapeJsonString(ActiveProject),
			bProjectMatch ? TEXT("true") : TEXT("false"),
			BoundPort,
			bIsPie ? TEXT("true") : TEXT("false"),
			*WcwSnapJumpBridgeInternal::EscapeJsonString(CurrentLevelShort));
		SendHttpResponseAndScheduleDrain(ClientSocket, Json, Callback);
		return;
	}

	if (PathPart.Equals(TEXT("/jump"), ESearchCase::IgnoreCase))
	{
		if (!RequestedProject.IsEmpty() && !RequestedProject.Equals(ActiveProject, ESearchCase::IgnoreCase))
		{
			const FString Msg = FString::Printf(
				TEXT("Running Unreal Editor project is '%s' (report expects '%s')."),
				*ActiveProject, *RequestedProject);
			const FString Json = FString::Printf(
				TEXT("{\"ok\":false,\"route\":\"%s\",\"project\":\"%s\",\"pie\":%s,\"message\":\"%s\"}"),
				WcwSnapJumpBridgeInternal::RouteToToken(EWcwSnapJumpBridgeRoute::ProjectMismatch),
				*WcwSnapJumpBridgeInternal::EscapeJsonString(ActiveProject),
				bIsPie ? TEXT("true") : TEXT("false"),
				*WcwSnapJumpBridgeInternal::EscapeJsonString(Msg));
			SendHttpResponseAndScheduleDrain(ClientSocket, Json, Callback);
			return;
		}

		const FString RequestedId = Params.FindRef(TEXT("id"));
		const FWcwSnapJumpData* MatchedSnap = FindWhitelistedSnapshot(RequestedId);
		if (!MatchedSnap)
		{
			const FString Msg = TEXT("Snapshot PNG/JSON is not present in this project's Saved/Screenshots/<Platform>/WcwSnapJump or DataTable.");
			const FString Json = FString::Printf(
				TEXT("{\"ok\":false,\"route\":\"%s\",\"project\":\"%s\",\"pie\":%s,\"message\":\"%s\"}"),
				WcwSnapJumpBridgeInternal::RouteToToken(EWcwSnapJumpBridgeRoute::SnapshotNotFound),
				*WcwSnapJumpBridgeInternal::EscapeJsonString(ActiveProject),
				bIsPie ? TEXT("true") : TEXT("false"),
				*WcwSnapJumpBridgeInternal::EscapeJsonString(Msg));
			SendHttpResponseAndScheduleDrain(ClientSocket, Json, Callback);
			return;
		}

		bool bNeedsCrossMap = false;
		FString RouteMsg;
		const EWcwSnapJumpBridgeRoute Route = EvaluateJumpRoute(
			*MatchedSnap,
			&CustomEditorViewportJumpDelegate,
			bNeedsCrossMap,
			RouteMsg);

		const bool bQueued = (Route == EWcwSnapJumpBridgeRoute::QueuedPie || Route == EWcwSnapJumpBridgeRoute::QueuedEditor);
		if (bQueued)
		{
			PendingJump.SnapData = *MatchedSnap;
			PendingJump.bValid = true;
		}

		const FString Json = FString::Printf(
			TEXT("{\"ok\":%s,\"route\":\"%s\",\"project\":\"%s\",\"pie\":%s,\"crossMap\":%s,\"message\":\"%s\"}"),
			bQueued ? TEXT("true") : TEXT("false"),
			WcwSnapJumpBridgeInternal::RouteToToken(Route),
			*WcwSnapJumpBridgeInternal::EscapeJsonString(ActiveProject),
			bIsPie ? TEXT("true") : TEXT("false"),
			bNeedsCrossMap ? TEXT("true") : TEXT("false"),
			*WcwSnapJumpBridgeInternal::EscapeJsonString(RouteMsg));
		SendHttpResponseAndScheduleDrain(ClientSocket, Json, Callback);
		return;
	}

	SendHttpResponseAndScheduleDrain(ClientSocket, TEXT("{\"ok\":false,\"error\":\"unknown_endpoint\"}"), Callback);
}

void FWcwSnapJumpEditorBridge::SendHttpResponseAndScheduleDrain(
	FSocket* ClientSocket,
	const FString& JsonBody,
	const FString& SanitizedCallback)
{
	if (!ClientSocket)
	{
		return;
	}

	const bool bIsJsonp = !SanitizedCallback.IsEmpty();
	const FString PayloadBody = bIsJsonp
		? FString::Printf(TEXT("/**/typeof %s==='function'&&%s(%s);"), *SanitizedCallback, *SanitizedCallback, *JsonBody)
		: JsonBody;

	FTCHARToUTF8 BodyUtf8(*PayloadBody);
	const int32 ContentLength = BodyUtf8.Length();

	const FString Headers = FString::Printf(
		TEXT("HTTP/1.1 200 OK\r\n")
		TEXT("Content-Type: %s; charset=utf-8\r\n")
		TEXT("Content-Length: %d\r\n")
		TEXT("Cache-Control: no-store, no-cache, must-revalidate\r\n")
		TEXT("Access-Control-Allow-Origin: *\r\n")
		TEXT("Access-Control-Allow-Methods: GET, OPTIONS\r\n")
		TEXT("Access-Control-Allow-Headers: *\r\n")
		TEXT("Access-Control-Allow-Private-Network: true\r\n")
		TEXT("Connection: close\r\n\r\n"),
		bIsJsonp ? TEXT("application/javascript") : TEXT("application/json"),
		ContentLength);

	FTCHARToUTF8 HeaderUtf8(*Headers);
	TArray<uint8> Packet;
	Packet.Reserve(HeaderUtf8.Length() + ContentLength);
	Packet.Append(reinterpret_cast<const uint8*>(HeaderUtf8.Get()), HeaderUtf8.Length());
	Packet.Append(reinterpret_cast<const uint8*>(BodyUtf8.Get()), ContentLength);

	int32 TotalSent = 0;
	int32 Attempts = 0;
	while (TotalSent < Packet.Num() && Attempts < 16)
	{
		int32 BytesSent = 0;
		if (!ClientSocket->Send(Packet.GetData() + TotalSent, Packet.Num() - TotalSent, BytesSent))
		{
			break;
		}
		if (BytesSent <= 0)
		{
			break;
		}
		TotalSent += BytesSent;
		++Attempts;
	}

	FDrainingCloseSocket DrainEntry;
	DrainEntry.Socket = ClientSocket;
	DrainEntry.CloseAtSeconds = FPlatformTime::Seconds() + 0.20;
	ClosingSockets.Add(DrainEntry);
}
