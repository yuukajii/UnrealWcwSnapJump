// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "WcwSnapJumpEditorSettings.generated.h"

/**
 * Editor-only settings for Standalone HTML Catalog Export and the 127.0.0.1 Instant-ACK Editor Jump Bridge (v0.3.0+).
 * Saved to Config/DefaultEditor.ini; completely isolated inside WcwSnapJumpEditor so zero Editor/socket settings enter packaged builds.
 */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "Wcw Snap Jump (HTML)"))
class WCWSNAPJUMPEDITOR_API UWcwSnapJumpEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UWcwSnapJumpEditorSettings();

	//~ Begin UDeveloperSettings Interface
	virtual FName GetContainerName() const override { return FName(TEXT("Project")); }
	virtual FName GetCategoryName() const override { return FName(TEXT("Extension")); }
	//~ End UDeveloperSettings Interface

	/**
	 * Master failsafe toggle for the 127.0.0.1 loopback Editor Jump Bridge in Unreal Editor.
	 * Always disabled automatically when running Commandlets (-run=...) or non-Editor targets.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Editor Jump Bridge")
	bool bEnableEditorJumpBridge = true;

	/**
	 * Start of the 127.0.0.1 loopback TCP port scan range (default: 48741..48755).
	 * Kept separate from WcwCookRadar (38420..38434) and WcwSmartLod (48721..48735) so multiple WCW plugins and multiple UE Editors coexist cleanly.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Editor Jump Bridge", meta = (ClampMin = "1024", ClampMax = "65520", EditCondition = "bEnableEditorJumpBridge"))
	int32 BridgePortRangeStart = 48741;

	/** End of the 127.0.0.1 loopback TCP port scan range (inclusive). */
	UPROPERTY(Config, EditAnywhere, Category = "Editor Jump Bridge", meta = (ClampMin = "1024", ClampMax = "65535", EditCondition = "bEnableEditorJumpBridge"))
	int32 BridgePortRangeEnd = 48755;

	/**
	 * When jumping in non-PIE Editor mode (from the HTML Catalog or Wcw SnapJump Viewer) to a snapshot captured on a different PersistentLevel:
	 * if true, verifies the target .umap exists on disk, prompts to save any dirty map packages, opens the target .umap, restores StreamLevel visibility, and moves the viewport camera.
	 * If false (or if the target level name is a custom runtime stage ID not backed by a .umap), non-PIE jump safely abstains and instructs the user to run PIE or use Copy Cmd.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Editor Jump Bridge")
	bool bAllowCrossMapLoadInNonPieEditor = true;

	/** Relative folder inside <Project>/Saved/ where index.html, snapjump_catalog.js, and thumbs/ are written. */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report")
	FString HtmlReportDirectoryRelative = TEXT("WcwSnapJumpReport");

	/** Automatically generate/refresh the Standalone HTML Telemetry Catalog whenever 'Import Textures & Build DataTable (For Package)' runs. */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report")
	bool bExportHtmlOnDataTableBuild = true;

	/** Automatically open the HTML Catalog in the default web browser after DataTable builds (manual 'Export HTML Report' always opens the browser). */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report", meta = (EditCondition = "bExportHtmlOnDataTableBuild"))
	bool bAutoOpenHtmlOnDataTableBuild = false;

	/**
	 * Generate lightweight aspect-preserved JPEG thumbnails (max 320px, quality 82) under thumbs/ incrementally.
	 * Enables smooth scrolling across hundreds of 4K captures and ensures zero broken thumbnails even when sharing the report folder without raw PNGs.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report")
	bool bGenerateJpegThumbnails = true;

	/**
	 * Optional: Also copy full-resolution source .png files into <ReportDir>/images/ during export.
	 * Turn ON when zipping <ReportDir> alone for external archiving where 1:1 full-resolution zoom is required offline.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report")
	bool bBundleFullResPngsInReport = false;

	/** Default frame-time budget threshold (in milliseconds) selected initially in the HTML Catalog (e.g. 16.67 for 60 FPS, 33.33 for 30 FPS). */
	UPROPERTY(Config, EditAnywhere, Category = "HTML Report", meta = (ClampMin = "4.0", ClampMax = "100.0"))
	float DefaultFrameBudgetMs = 16.67f;

	/** Resolve full absolute path to <Project>/Saved/<HtmlReportDirectoryRelative>. */
	static FString GetResolvedHtmlReportDirectory();
};
