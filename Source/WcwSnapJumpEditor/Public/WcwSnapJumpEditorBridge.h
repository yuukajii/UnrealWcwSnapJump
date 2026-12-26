// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "WcwSnapJumpTypes.h"

class FSocket;

/**
 * Pre-flight routing classification returned in < 1 ms by the 127.0.0.1 Instant-ACK Loopback Bridge (v0.3.0+).
 */
enum class EWcwSnapJumpBridgeRoute : uint8
{
	/** Active PIE session detected; routed to UWcwSnapJumpSubsystem so full Title UWcwSnapJumpHandler logic runs. */
	QueuedPie,

	/** Non-PIE Editor viewport jump validated (same world/sublevel, custom Editor delegate, or verified disk .umap). */
	QueuedEditor,

	/** Target level cannot be opened directly in non-PIE Editor (custom runtime stage loader, missing .umap, or transient map). */
	RequiresPie,

	/** Running Editor's FApp::GetProjectName() does not match the HTML report's project identifier. */
	ProjectMismatch,

	/** Requested snapshot ID does not exist in local ScanSnapDirectory() or DefaultSnapJumpDataTable. */
	SnapshotNotFound,

	/** Jump was cancelled interactively by the user (e.g. cancelled SaveDirtyPackages prompt). */
	CancelledByUser
};

/**
 * Optional Editor-module delegate allowing a Title's own Editor module to hook non-PIE viewport stage loading
 * without introducing any UnrealEd dependencies into the Runtime WcwSnapJump module.
 */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FWcwSnapJumpCustomEditorJumpDelegate, const FWcwSnapJumpData& /*SnapData*/, FString& /*OutErrorMessage*/);

/**
 * Non-blocking 127.0.0.1 Instant-ACK Loopback HTTP/JSONP Bridge for jumping from the Standalone HTML Catalog
 * into Unreal Editor (PIE-first routing + verified non-PIE .umap camera/StreamLevel jump + safe fallback).
 *
 * Security & Stability Guarantees:
 * - Binds strictly to 127.0.0.1 (SetLoopbackAddress, SetReuseAddr(false), ports 48741..48755).
 * - Disabled automatically in Commandlets (-run=...) and absent from packaged builds (WcwSnapJumpEditor only).
 * - Accepts only whitelisted Snapshot IDs resolved against local ScanSnapDirectory / DefaultSnapJumpDataTable (never arbitrary file paths or console commands).
 * - Replies HTTP 200 OK in < 1 ms before any synchronous map load or modal dialog, drains client sockets for 0.20s to prevent Winsock TCP RST,
 *   and executes the actual PIE / Editor jump on the next GameThread FTSTicker tick.
 */
class WCWSNAPJUMPEDITOR_API FWcwSnapJumpEditorBridge
{
public:
	FWcwSnapJumpEditorBridge();
	~FWcwSnapJumpEditorBridge();

	/** Starts listening on 127.0.0.1 if enabled and not running a commandlet. */
	void Startup();

	/** Cleanly closes all client/listen sockets and unregisters tickers/delegates. Safe to call multiple times. */
	void Shutdown();

	/** Returns true when actively bound and listening on 127.0.0.1. */
	bool IsListening() const { return ListenSocket != nullptr && BoundPort > 0; }

	/** Bound loopback TCP port (e.g. 48741), or 0 if inactive. */
	int32 GetBoundPort() const { return BoundPort; }

	/** Register an optional Title Editor-side non-PIE jump handler. */
	void SetCustomEditorViewportJumpDelegate(FWcwSnapJumpCustomEditorJumpDelegate InDelegate);

	/** Force-refresh the cached SnapshotId -> FWcwSnapJumpData lookup table on next request. */
	void InvalidateSnapshotCache();

	/**
	 * Fast (< 1 ms, zero asset load) pre-flight check classifying whether SnapData can jump right now in PIE or Non-PIE Editor.
	 */
	static EWcwSnapJumpBridgeRoute EvaluateJumpRoute(
		const FWcwSnapJumpData& SnapData,
		const FWcwSnapJumpCustomEditorJumpDelegate* OptionalCustomDelegate,
		bool& bOutNeedsCrossMapLoad,
		FString& OutMessage);

	/**
	 * Executes the jump on the GameThread (used by both deferred bridge jumps and Wcw SnapJump Viewer clicks).
	 */
	static EWcwSnapJumpBridgeRoute ExecuteEditorOrPieJump(
		const FWcwSnapJumpData& SnapData,
		const FWcwSnapJumpCustomEditorJumpDelegate* OptionalCustomDelegate,
		bool bBringEditorToFront,
		FString& OutMessage);

	/** Canonical snapshot identifier derived from SourceFilePath / CaptureTag (used in HTML catalog and bridge lookups). */
	static FString MakeCanonicalSnapshotId(const FWcwSnapJumpData& SnapData, int32 FallbackIndex = 0);

private:
	struct FPendingReadClient
	{
		FSocket* Socket = nullptr;
		double AcceptedAtSeconds = 0.0;
		TArray<uint8> Buffer;
	};

	struct FDrainingCloseSocket
	{
		FSocket* Socket = nullptr;
		double CloseAtSeconds = 0.0;
	};

	struct FDeferredJumpTask
	{
		bool bValid = false;
		FWcwSnapJumpData SnapData;
	};

	bool TickBridge(float DeltaTime);
	void HandleOnPreExit();
	void ProcessHttpRequest(FSocket* ClientSocket, const FString& RawRequestText);
	void SendHttpResponseAndScheduleDrain(FSocket* ClientSocket, const FString& JsonBody, const FString& SanitizedCallback);
	void RefreshSnapshotCacheIfNeeded(bool bForce);
	const FWcwSnapJumpData* FindWhitelistedSnapshot(const FString& InSnapId);

private:
	FSocket* ListenSocket = nullptr;
	int32 BoundPort = 0;
	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle PreExitHandle;

	TArray<FPendingReadClient> ActiveClients;
	TArray<FDrainingCloseSocket> ClosingSockets;
	FDeferredJumpTask PendingJump;

	TMap<FString, FWcwSnapJumpData> CachedSnapshotsById;
	double LastCacheRefreshSeconds = -1000.0;

	FWcwSnapJumpCustomEditorJumpDelegate CustomEditorViewportJumpDelegate;
};
