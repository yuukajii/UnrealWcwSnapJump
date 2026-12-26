// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "WcwSnapJumpTypes.h"

/**
 * Export configuration passed to FWcwSnapJumpHtmlExporter::ExportCatalog (v0.3.0+).
 */
struct WCWSNAPJUMPEDITOR_API FWcwSnapJumpHtmlExportOptions
{
	/** Destination directory (defaults to UWcwSnapJumpEditorSettings::GetResolvedHtmlReportDirectory()). */
	FString OutputDirectory;

	/** Origin label recorded in snapjump_catalog.js ("ManualExport" or "DataTableBuild"). */
	FString SourceMode = TEXT("ManualExport");

	/** Optional package path of the linked UDataTable when exported alongside DataTable build. */
	FString LinkedDataTablePackagePath;

	/** Canonical snapshot IDs currently baked into the project's DefaultSnapJumpDataTable. */
	TSet<FString> DataTableSnapIds;

	/** Generate lightweight 320px aspect-preserved JPEG thumbnails in <OutputDirectory>/thumbs/. */
	bool bGenerateJpegThumbnails = true;

	/** Also copy full-resolution source PNGs into <OutputDirectory>/images/ for standalone external ZIP archiving. */
	bool bBundleFullResPngs = false;

	/** Open index.html in the user's default browser via LaunchFileInDefaultExternalApplication upon completion. */
	bool bOpenInBrowser = false;

	/** Default frame-time budget in ms highlighted on initial load (e.g. 16.67 or 33.33). */
	float DefaultFrameBudgetMs = 16.67f;
};

/**
 * Summary metrics returned by FWcwSnapJumpHtmlExporter::ExportCatalog.
 */
struct WCWSNAPJUMPEDITOR_API FWcwSnapJumpHtmlExportResult
{
	bool bSuccess = false;
	FString HtmlFilePath;
	FString JsDataFilePath;
	int32 ExportedSnapshotCount = 0;
	int32 GeneratedThumbnailCount = 0;
	int32 ReusedThumbnailCount = 0;
	FString ErrorMessage;
};

/**
 * Standalone, server-free (`file://` direct-open) HTML Telemetry Catalog & JS Payload Exporter for WcwSnapJump (v0.3.0+).
 *
 * Conforms to WCW Standalone HTML Report Standards (Vol.65):
 * - BOM-less UTF-8 stream generation with `*.tmp` atomic commit (`FWcwAtomicReportFile`) so partial writes never corrupt reports.
 * - Safe JS literal escaping (`<`, `>`, `&`, U+2028, U+2029) and NaN/Inf numeric guards (`FWcwReportJsWriter`).
 * - CORS-free `<script src="./snapjump_catalog.js">` architecture with `<meta name="wcw-plugin-version" content="0.3.0-beta">`.
 * - Instant client-side Bilingual (`Japanese | English`) switch (`localStorage`), GPU Pass facet filter, 2-shot Before/After Pin Compare,
 *   CSV export, Redmine ticket links, and 127.0.0.1 Instant-ACK JSONP Editor Jump integration.
 */
class WCWSNAPJUMPEDITOR_API FWcwSnapJumpHtmlExporter
{
public:
	/**
	 * Exports index.html, snapjump_catalog.js, and incremental JPEG thumbnails for the provided snapshots.
	 */
	static FWcwSnapJumpHtmlExportResult ExportCatalog(
		const TArray<FWcwSnapJumpData>& InSnapshots,
		const FWcwSnapJumpHtmlExportOptions& InOptions);

	/**
	 * Convenience helper building options from UWcwSnapJumpEditorSettings, auto-collecting DataTable row membership
	 * and scanning snapshots if InSnapshots is empty.
	 */
	static FWcwSnapJumpHtmlExportResult ExportFromCurrentProjectState(
		const TArray<FWcwSnapJumpData>* OptionalPreScannedSnapshots,
		const FString& InSourceMode,
		const FString& InLinkedDataTablePath,
		bool bOpenBrowser);
};
