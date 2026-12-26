// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#include "WcwSnapJumpHtmlExporter.h"
#include "WcwSnapJumpEditorBridge.h"
#include "WcwSnapJumpEditorSettings.h"
#include "WcwRedmineClient.h"
#include "WcwSnapJumpRedmineSettings.h"
#include "WcwSnapJumpLibrary.h"
#include "WcwSnapJumpModule.h"
#include "WcwSnapJumpSettings.h"
#include "Engine/DataTable.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/App.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace WcwSnapJumpReportStandard
{
	static FString GetPluginVersionStamp()
	{
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("WcwSnapJump")))
		{
			const FPluginDescriptor& Desc = Plugin->GetDescriptor();
			if (!Desc.VersionName.IsEmpty())
			{
				return Desc.bIsBetaVersion && !Desc.VersionName.Contains(TEXT("beta"), ESearchCase::IgnoreCase)
					? (Desc.VersionName + TEXT("-beta"))
					: Desc.VersionName;
			}
		}
		return TEXT("0.3.0-beta");
	}

	/**
	 * Vol.65-compliant atomic BOM-less UTF-8 file writer (*.tmp staging -> atomic Move commit).
	 */
	class FWcwAtomicReportFile
	{
	public:
		static bool WriteUtf8BomlessAtomic(const FString& FinalFilePath, const TArray<uint8>& Utf8Bytes, FString& OutError)
		{
			const FString ParentDir = FPaths::GetPath(FinalFilePath);
			if (!ParentDir.IsEmpty())
			{
				IFileManager::Get().MakeDirectory(*ParentDir, true);
			}

			const FString TempFilePath = FString::Printf(TEXT("%s.%s.tmp"), *FinalFilePath, *FGuid::NewGuid().ToString(EGuidFormats::Short));
			if (!FFileHelper::SaveArrayToFile(Utf8Bytes, *TempFilePath))
			{
				OutError = FString::Printf(TEXT("Failed to write temporary report file '%s'."), *TempFilePath);
				return false;
			}

			if (!IFileManager::Get().Move(*FinalFilePath, *TempFilePath, /*Replace=*/true, /*EvenIfReadOnly=*/true))
			{
				IFileManager::Get().Delete(*TempFilePath, false, true, true);
				OutError = FString::Printf(TEXT("Failed to commit atomic report file '%s'."), *FinalFilePath);
				return false;
			}

			return true;
		}

		static bool WriteStringUtf8BomlessAtomic(const FString& FinalFilePath, const FString& InText, FString& OutError)
		{
			FTCHARToUTF8 Utf8Conv(*InText);
			TArray<uint8> RawBytes;
			if (Utf8Conv.Length() > 0)
			{
				RawBytes.Append(reinterpret_cast<const uint8*>(Utf8Conv.Get()), Utf8Conv.Length());
			}
			return WriteUtf8BomlessAtomic(FinalFilePath, RawBytes, OutError);
		}
	};

	/**
	 * Vol.65-compliant JS payload writer escaping HTML/script boundary characters (<, >, &, U+2028, U+2029)
	 * and guarding NaN / Inf floating-point numbers.
	 */
	class FWcwReportJsWriter
	{
	public:
		static void AppendQuotedString(FString& Out, const FString& InValue)
		{
			Out.AppendChar(TEXT('"'));
			for (int32 i = 0; i < InValue.Len(); ++i)
			{
				const uint32 Code = static_cast<uint32>(static_cast<uint16>(InValue[i]));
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
			Out.AppendChar(TEXT('"'));
		}

		static FString SafeFloat(double InValue, int32 Decimals = 2)
		{
			if (!FMath::IsFinite(InValue))
			{
				return TEXT("0");
			}
			if (Decimals <= 0)
			{
				return FString::Printf(TEXT("%.0f"), InValue);
			}
			if (Decimals == 1)
			{
				return FString::Printf(TEXT("%.1f"), InValue);
			}
			return FString::Printf(TEXT("%.2f"), InValue);
		}
	};

	static FString FormatCurrentJstTimestamp()
	{
		const FDateTime JstNow = FDateTime::UtcNow() + FTimespan::FromHours(9);
		return FString::Printf(
			TEXT("%04d-%02d-%02d %02d:%02d:%02d JST"),
			JstNow.GetYear(),
			JstNow.GetMonth(),
			JstNow.GetDay(),
			JstNow.GetHour(),
			JstNow.GetMinute(),
			JstNow.GetSecond());
	}

	static FString SanitizeFileStem(const FString& InStem)
	{
		FString Out;
		Out.Reserve(InStem.Len());
		for (int32 i = 0; i < InStem.Len(); ++i)
		{
			const TCHAR C = InStem[i];
			if (FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('-') || C == TEXT('.'))
			{
				Out.AppendChar(C);
			}
			else
			{
				Out.AppendChar(TEXT('_'));
			}
		}
		return Out.IsEmpty() ? TEXT("Snap") : Out;
	}

	static FString ComputeRelativeWebPath(const FString& BaseFolderFull, const FString& TargetFileFull)
	{
		FString BaseDirWithSlash = FPaths::ConvertRelativePathToFull(BaseFolderFull);
		FPaths::NormalizeDirectoryName(BaseDirWithSlash);
		BaseDirWithSlash += TEXT("/");

		FString RelPath = FPaths::ConvertRelativePathToFull(TargetFileFull);
		FPaths::NormalizeFilename(RelPath);
		if (FPaths::MakePathRelativeTo(RelPath, *BaseDirWithSlash))
		{
			RelPath.ReplaceInline(TEXT("\\"), TEXT("/"));
			return RelPath;
		}
		return FString();
	}

	static bool GenerateOrReuseJpegThumbnail(
		const FString& SourcePngFullPath,
		const FString& DestJpegFullPath,
		bool& bOutReusedExisting)
	{
		bOutReusedExisting = false;
		IFileManager& FM = IFileManager::Get();
		if (!FM.FileExists(*SourcePngFullPath))
		{
			return false;
		}

		if (FM.FileExists(*DestJpegFullPath))
		{
			const FDateTime SrcTime = FM.GetTimeStamp(*SourcePngFullPath);
			const FDateTime DstTime = FM.GetTimeStamp(*DestJpegFullPath);
			if (DstTime >= SrcTime && FM.FileSize(*DestJpegFullPath) > 0)
			{
				bOutReusedExisting = true;
				return true;
			}
		}

		TArray<uint8> PngBytes;
		if (!FFileHelper::LoadFileToArray(PngBytes, *SourcePngFullPath))
		{
			return false;
		}

		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		TSharedPtr<IImageWrapper> PngReader = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		if (!PngReader.IsValid() || !PngReader->SetCompressed(PngBytes.GetData(), PngBytes.Num()))
		{
			return false;
		}

		TArray64<uint8> SrcBgra;
		if (!PngReader->GetRaw(ERGBFormat::BGRA, 8, SrcBgra))
		{
			return false;
		}

		const int32 SrcW = PngReader->GetWidth();
		const int32 SrcH = PngReader->GetHeight();
		if (SrcW <= 0 || SrcH <= 0)
		{
			return false;
		}

		constexpr int32 MaxThumbDim = 320;
		int32 DstW = SrcW;
		int32 DstH = SrcH;
		if (SrcW > MaxThumbDim || SrcH > MaxThumbDim)
		{
			if (SrcW >= SrcH)
			{
				DstW = MaxThumbDim;
				DstH = FMath::Max(1, FMath::RoundToInt((static_cast<float>(SrcH) * static_cast<float>(MaxThumbDim)) / static_cast<float>(SrcW)));
			}
			else
			{
				DstH = MaxThumbDim;
				DstW = FMath::Max(1, FMath::RoundToInt((static_cast<float>(SrcW) * static_cast<float>(MaxThumbDim)) / static_cast<float>(SrcH)));
			}
		}

		TArray<uint8> DstBgra;
		DstBgra.SetNumUninitialized(DstW * DstH * 4);
		const uint8* SrcPtr = SrcBgra.GetData();

		for (int32 Y = 0; Y < DstH; ++Y)
		{
			const int32 Y0 = (Y * SrcH) / DstH;
			const int32 Y1 = FMath::Clamp(((Y + 1) * SrcH) / DstH, Y0 + 1, SrcH);
			for (int32 X = 0; X < DstW; ++X)
			{
				const int32 X0 = (X * SrcW) / DstW;
				const int32 X1 = FMath::Clamp(((X + 1) * SrcW) / DstW, X0 + 1, SrcW);

				uint32 SumB = 0;
				uint32 SumG = 0;
				uint32 SumR = 0;
				uint32 Count = 0;
				for (int32 Sy = Y0; Sy < Y1; ++Sy)
				{
					const int64 RowBase = static_cast<int64>(Sy) * static_cast<int64>(SrcW) * 4;
					for (int32 Sx = X0; Sx < X1; ++Sx)
					{
						const int64 Off = RowBase + static_cast<int64>(Sx) * 4;
						SumB += SrcPtr[Off + 0];
						SumG += SrcPtr[Off + 1];
						SumR += SrcPtr[Off + 2];
						++Count;
					}
				}

				const int32 DstOff = (Y * DstW + X) * 4;
				if (Count > 0)
				{
					DstBgra[DstOff + 0] = static_cast<uint8>(SumB / Count);
					DstBgra[DstOff + 1] = static_cast<uint8>(SumG / Count);
					DstBgra[DstOff + 2] = static_cast<uint8>(SumR / Count);
				}
				else
				{
					DstBgra[DstOff + 0] = 0;
					DstBgra[DstOff + 1] = 0;
					DstBgra[DstOff + 2] = 0;
				}
				DstBgra[DstOff + 3] = 255;
			}
		}

		TSharedPtr<IImageWrapper> JpegWriter = ImageWrapperModule.CreateImageWrapper(EImageFormat::JPEG);
		if (!JpegWriter.IsValid() || !JpegWriter->SetRaw(DstBgra.GetData(), DstBgra.Num(), DstW, DstH, ERGBFormat::BGRA, 8))
		{
			return false;
		}

		const TArray64<uint8>& JpegBytes64 = JpegWriter->GetCompressed(82);
		if (JpegBytes64.Num() <= 0)
		{
			return false;
		}

		TArray<uint8> JpegBytes;
		JpegBytes.Append(JpegBytes64.GetData(), static_cast<int32>(JpegBytes64.Num()));
		FString IgnoreErr;
		return FWcwAtomicReportFile::WriteUtf8BomlessAtomic(DestJpegFullPath, JpegBytes, IgnoreErr);
	}

	static bool EvaluateNonPieJumpableForCatalog(const FWcwSnapJumpData& Snap, FString& OutNote)
	{
		FString HandlerReason;
		if (!UWcwSnapJumpLibrary::CanExecuteEditorViewportJump(Snap, HandlerReason))
		{
			OutNote = HandlerReason.IsEmpty() ? TEXT("Custom Handler requires PIE") : HandlerReason;
			return false;
		}

		const FString RawPkg = !Snap.LevelPackageName.IsEmpty() ? Snap.LevelPackageName : Snap.LevelName;
		const FString NormPkg = UWcwSnapJumpLibrary::NormalizeLevelPackagePath(RawPkg);
		if (NormPkg.IsEmpty() || UWcwSnapJumpLibrary::IsTransientStreamingLevelPackage(NormPkg))
		{
			OutNote = TEXT("Transient level path");
			return false;
		}

		if (NormPkg.StartsWith(TEXT("/")) && FPackageName::DoesPackageExist(NormPkg))
		{
			OutNote.Reset();
			return true;
		}

		OutNote = TEXT("Logical stage name / .umap not on local disk");
		return false;
	}

	// Chunked pure-ASCII standalone HTML viewer template (each chunk < 3 KB to prevent MSVC C2026 string literal truncation)
	static const ANSICHAR* GStandaloneCatalogHtmlChunks[] =
	{
		"<!DOCTYPE html>\n"
		"<html lang=\"ja\">\n"
		"<head>\n"
		"<meta charset=\"utf-8\">\n"
		"<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
		"<meta name=\"wcw-plugin-version\" content=\"0.3.0-beta\">\n"
		"<title>WCW SnapJump &#x2014; Telemetry & Scene Catalog</title>\n"
		"<style>\n"
		":root {\n"
		"  /* WCW Vol.65 Standalone HTML Report Design Tokens */\n"
		"  --wcw-bg: #14161b;\n"
		"  --wcw-panel: #1d2027;\n"
		"  --wcw-panel-alt: #171a20;\n"
		"  --wcw-header-th: #242832;\n"
		"  --wcw-border: #2e333e;\n"
		"  --wcw-text: #e5e7eb;\n"
		"  --wcw-muted: #9ca3af;\n"
		"  --wcw-accent: #4da3ff;\n"
		"  --wcw-ok: #22c55e;\n"
		"  --wcw-warn: #f59e0b;\n"
		"  --wcw-crit: #ef4444;\n"
		"  /* SnapJump aliases mapped to Vol.65 tokens */\n"
		"  --bg-base: var(--wcw-bg);\n"
		"  --bg-panel: var(--wcw-panel);\n"
		"  --bg-elev: var(--wcw-panel-alt);\n"
		"  --bg-hover: var(--wcw-header-th);\n"
		"  --border: var(--wcw-border);\n"
		"  --border-hi: #424958;\n"
		"  --txt-main: var(--wcw-text);\n"
		"  --txt-sub: var(--wcw-muted);\n"
		"  --txt-dim: #7c8494;\n"
		"  --accent: var(--wcw-accent);\n"
		"  --accent-bg: rgba(77,163,255,0.12);\n"
		"  --ok: var(--wcw-ok);\n"
		"  --ok-bg: rgba(34,197,94,0.14);\n"
		"  --warn: var(--wcw-warn);\n"
		"  --warn-bg: rgba(245,158,11,0.18);\n"
		"  --bad: var(--wcw-crit);\n"
		"  --bad-bg: rgba(239,68,68,0.20);\n"
		"  --mono: Consolas, \"Cascadia Mono\", ui-monospace, SFMono-Regular, Menlo, monospace;\n"
		"  --sans: \"Segoe UI\", \"Yu Gothic UI\", \"Meiryo\", sans-serif;\n"
		"}\n"
		"* { box-sizing: border-box; }\n"
		"body {\n"
		"  margin: 0;\n"
		"  background: var(--bg-base);\n"
		"  color: var(--txt-main);\n"
		"  font-family: var(--sans);\n"
		"  font-size: 13px;\n"
		"  line-height: 1.45;\n"
		"}\n"
		".num { font-family: var(--mono); font-variant-numeric: tabular-nums; }\n"
		".wrap { max-width: 1720px; margin: 0 auto; padding: 16px 20px 88px; }\n"
		"\n"
		"/* Header */\n"
		".topbar {\n"
		"  display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;\n"
		"  gap: 12px; padding: 14px 18px; background: var(--bg-panel);\n"
		"  border: 1px solid var(--border); border-radius: 10px; margin-bottom: 14px;\n"
		"}\n"
		".brand { display: flex; align-items: center; gap: 12px; flex-wrap: wrap; }\n"
		".brand-badge {\n"
		"  background: linear-gradient(135deg, #0284c7, #2563eb);\n"
		"  color: #fff; font-weight: 700; font-size: 11px; letter-spacing: 0.05em;\n"
		"  padding: 4px 8px; border-radius: 5px;\n"
		"}\n"
		".brand-title { font-size: 17px; font-weight: 700; margin: 0; }\n"
		".meta-pills { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; color: var(--txt-sub); font-size: 12px; }\n"
		".pill {\n"
		"  display: inline-flex; align-items: center; gap: 5px;\n"
		"  padding: 3px 9px; border-radius: 999px; background: var(--bg-elev);\n"
		"  border: 1px solid var(--border); font-size: 11.5px; color: var(--txt-sub);\n"
		"}\n"
		".pill-dt { color: #93c5fd; border-color: rgba(147,197,253,0.35); background: rgba(37,99,235,0.16); }\n"
		"\n"
		".top-right { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }\n"
		".bridge-pill {\n"
		"  display: inline-flex; align-items: center; gap: 7px; padding: 5px 11px;\n"
		"  bor",

		"der-radius: 999px; font-size: 12px; font-weight: 600;\n"
		"  border: 1px solid var(--border); background: var(--bg-elev); color: var(--txt-sub);\n"
		"}\n"
		".bridge-dot { width: 8px; height: 8px; border-radius: 50%; background: var(--txt-dim); }\n"
		".bridge-pill.pie { color: #4ade80; border-color: rgba(34,197,94,0.45); background: var(--ok-bg); }\n"
		".bridge-pill.pie .bridge-dot { background: var(--ok); box-shadow: 0 0 8px var(--ok); }\n"
		".bridge-pill.ed { color: #38bdf8; border-color: rgba(56,189,248,0.45); background: var(--accent-bg); }\n"
		".bridge-pill.ed .bridge-dot { background: var(--accent); box-shadow: 0 0 8px var(--accent); }\n"
		"\n"
		"button, select, input[type=\"text\"] {\n"
		"  font-family: inherit; font-size: 12.5px; color: var(--txt-main);\n"
		"  background: var(--bg-elev); border: 1px solid var(--border);\n"
		"  border-radius: 6px; padding: 6px 10px; outline: none;\n"
		"}\n"
		"button { cursor: pointer; transition: background 0.12s, border-color 0.12s; }\n"
		"button:hover { background: var(--bg-hover); border-color: var(--border-hi); }\n"
		"select:focus, input[type=\"text\"]:focus { border-color: var(--accent); }\n"
		".btn-primary { background: #0284c7; border-color: #0ea5e9; color: #fff; font-weight: 600; }\n"
		".btn-primary:hover { background: #0369a1; border-color: #38bdf8; }\n"
		".btn-warn { background: rgba(245,158,11,0.18); border-color: rgba(245,158,11,0.5); color: #fcd34d; font-weight: 600; }\n"
		".btn-sm { padding: 4px 8px; font-size: 11.5px; }\n"
		"\n"
		"/* KPI Strip */\n"
		".kpi-grid {\n"
		"  display: grid; grid-template-columns: repeat(auto-fit, minmax(210px, 1fr));\n"
		"  gap: 10px; margin-bottom: 14px;\n"
		"}\n"
		".kpi-card {\n"
		"  background: var(--bg-panel); border: 1px solid var(--border);\n"
		"  border-radius: 9px; padding: 11px 14px;\n"
		"}\n"
		".kpi-card.clickable { cursor: pointer; }\n"
		".kpi-card.clickable:hover { border-color: var(--accent); }\n"
		".kpi-label { color: var(--txt-sub); font-size: 11.5px; margin-bottom: 4px; }\n"
		".kpi-val { font-size: 20px; font-weight: 700; font-family: var(--mono); }\n"
		".kpi-sub { color: var(--txt-dim); font-size: 11.5px; margin-top: 2px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }\n"
		"\n"
		"/* Filter Bar */\n"
		".filter-panel {\n"
		"  background: var(--bg-panel); border: 1px solid var(--border);\n"
		"  border-radius: 10px; padding: 12px 14px; margin-bottom: 14px;\n"
		"  display: flex; flex-direction: column; gap: 10px;\n"
		"}\n"
		".filter-row { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }\n"
		".search-box { flex: 1 1 260px; min-width: 220px; }\n"
		".chip-group { display: flex; flex-wrap: wrap; gap: 5px; align-items: center; }\n"
		".chip {\n"
		"  padding: 4px 10px; border-radius: 999px; font-size: 11.5px;\n"
		"  background: var(--bg-elev); border: 1px solid var(--border); color: var(--txt-sub);\n"
		"  cursor: pointer; user-select: none;\n"
		"}\n"
		".chip.active { background: var(--accent-bg); border-color: var(--accent); color: #7dd3fc; font-weight: 600; }\n"
		".filter-label { color: v",

		"ar(--txt-dim); font-size: 11.5px; font-weight: 600; margin-right: 2px; }\n"
		"\n"
		"/* Table */\n"
		".table-wrap {\n"
		"  background: var(--bg-panel); border: 1px solid var(--border);\n"
		"  border-radius: 10px; overflow-x: auto;\n"
		"}\n"
		"table.catalog-table { width: 100%; border-collapse: collapse; min-width: 1200px; }\n"
		".catalog-table > thead > tr > th {\n"
		"  background: var(--wcw-header-th); color: var(--txt-sub); font-weight: 600; font-size: 11.5px;\n"
		"  text-align: left; padding: 10px 10px; border-bottom: 1px solid var(--border);\n"
		"  white-space: nowrap; user-select: none;\n"
		"}\n"
		".catalog-table > thead > tr > th.sortable { cursor: pointer; }\n"
		".catalog-table > thead > tr > th.sortable:hover { color: var(--txt-main); background: var(--bg-elev); }\n"
		".catalog-table > thead > tr > th.num-col,\n"
		".catalog-table > tbody > tr.catalog-row > td.num-col { text-align: right; white-space: nowrap; }\n"
		".catalog-table > tbody > tr.catalog-row {\n"
		"  border-bottom: 1px solid var(--border); transition: background 0.08s; cursor: pointer;\n"
		"}\n"
		".catalog-table > tbody > tr.catalog-row:hover { background: rgba(255,255,255,0.04); }\n"
		".catalog-table > tbody > tr.catalog-row.expanded-row { background: rgba(77,163,255,0.07); }\n"
		".catalog-table > tbody > tr.catalog-row.pinned-row { background: rgba(77,163,255,0.12); }\n"
		".catalog-table > tbody > tr.catalog-row > td { padding: 8px 10px; vertical-align: middle; }\n"
		".row-caret {\n"
		"  display: inline-block; width: 14px; font-size: 10px; color: var(--txt-sub);\n"
		"  user-select: none; vertical-align: middle;\n"
		"}\n"
		".gpu-pass-sub {\n"
		"  max-width: 245px; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; margin-left: auto;\n"
		"}\n"
		".lazy-detail-row > td.lazy-detail-cell {\n"
		"  background: var(--wcw-panel-alt); padding: 14px 18px 16px 22px;\n"
		"  border-bottom: 2px solid var(--border-hi);\n"
		"}\n"
		".sublevel-scroll {\n"
		"  max-height: 110px; overflow-y: auto; padding: 2px 0;\n"
		"}\n"
		"\n"
		".thumb-box {\n"
		"  width: 116px; height: 66px; border-radius: 6px; overflow: hidden;\n"
		"  background: #080b11; border: 1px solid var(--border); position: relative;\n"
		"  cursor: pointer; display: flex; align-items: center; justify-content: center;\n"
		"}\n"
		".thumb-box img { width: 100%; height: 100%; object-fit: cover; display: block; }\n"
		".thumb-fallback { color: var(--txt-dim); font-size: 10px; text-align: center; padding: 4px; }\n"
		"\n"
		".tag-title { font-weight: 600; color: var(--txt-main); cursor: pointer; }\n"
		".tag-title:hover { color: var(--accent); text-decoration: underline; }\n"
		".sub-line { font-size: 11px; color: var(--txt-dim); margin-top: 2px; }\n"
		".badge {\n"
		"  display: inline-block; padding: 1.5px 6px; border-radius: 4px;\n"
		"  font-size: 10.5px; font-weight: 600; font-family: var(--mono);\n"
		"}\n"
		".b-plat { background: #1e293b; color: #cbd5e1; border: 1px solid #334155; }\n"
		".b-plat.ps5 { background: rgba(37,99,235,0.2); color: #93c5fd; border-color: rgba(59,130,246,0.45); }\n"
		".b-plat.switch, ",

		".b-plat.switch2 { background: rgba(239,68,68,0.18); color: #fca5a5; border-color: rgba(239,68,68,0.4); }\n"
		".b-plat.xsx { background: rgba(34,197,94,0.18); color: #86efac; border-color: rgba(34,197,94,0.4); }\n"
		".b-ok { background: var(--ok-bg); color: #4ade80; }\n"
		".b-warn { background: var(--warn-bg); color: #fbbf24; }\n"
		".b-bad { background: var(--bad-bg); color: #f87171; }\n"
		".b-dt { background: rgba(56,189,248,0.16); color: #7dd3fc; margin-left: 4px; }\n"
		".b-rm {\n"
		"  background: rgba(168,85,247,0.18); color: #d8b4fe; border: 1px solid rgba(168,85,247,0.4);\n"
		"  text-decoration: none; margin-left: 4px;\n"
		"}\n"
		".b-rm:hover { background: rgba(168,85,247,0.32); }\n"
		"\n"
		".bound-tag { font-size: 10px; padding: 1px 5px; border-radius: 3px; font-weight: 700; margin-left: 4px; }\n"
		".bound-gpu { background: rgba(239,68,68,0.2); color: #fca5a5; }\n"
		".bound-game { background: rgba(245,158,11,0.2); color: #fcd34d; }\n"
		".bound-draw { background: rgba(56,189,248,0.2); color: #7dd3fc; }\n"
		"\n"
		".pass-bar-wrap { width: 140px; height: 5px; background: #0b0f17; border-radius: 3px; overflow: hidden; margin-top: 4px; }\n"
		".pass-bar-fill { height: 100%; background: linear-gradient(90deg, #38bdf8, #818cf8); }\n"
		"\n"
		".act-group { display: flex; gap: 5px; justify-content: flex-end; align-items: center; flex-wrap: nowrap; }\n"
		"\n"
		"/* Empty state */\n"
		".empty-box { padding: 42px 20px; text-align: center; color: var(--txt-sub); }\n"
		"\n"
		"/* Sticky Compare Bar */\n"
		".compare-bar {\n"
		"  position: fixed; bottom: 16px; left: 50%; transform: translateX(-50%);\n"
		"  background: #131c2e; border: 1px solid var(--accent); border-radius: 999px;\n"
		"  padding: 8px 16px; display: none; align-items: center; gap: 12px;\n"
		"  box-shadow: 0 10px 30px rgba(0,0,0,0.65); z-index: 90;\n"
		"}\n"
		".compare-bar.show { display: flex; }\n"
		"\n"
		"/* Modal */\n"
		".modal-backdrop {\n"
		"  position: fixed; inset: 0; background: rgba(4,7,12,0.82);\n"
		"  display: none; align-items: center; justify-content: center;\n"
		"  padding: 20px; z-index: 120;\n"
		"}\n"
		".modal-backdrop.open { display: flex; }\n"
		".modal-card {\n"
		"  background: var(--bg-panel); border: 1px solid var(--border-hi);\n"
		"  border-radius: 12px; max-width: 1240px; width: 100%; max-height: 90vh;\n"
		"  display: flex; flex-direction: column; overflow: hidden;\n"
		"  box-shadow: 0 20px 50px rgba(0,0,0,0.75);\n"
		"}\n"
		".modal-head {\n"
		"  padding: 13px 18px; background: #0f1623; border-bottom: 1px solid var(--border);\n"
		"  display: flex; align-items: center; justify-content: space-between; gap: 12px;\n"
		"}\n"
		".modal-title { font-size: 15px; font-weight: 700; margin: 0; }\n"
		".modal-body { padding: 18px; overflow-y: auto; }\n"
		".detail-grid { display: grid; grid-template-columns: minmax(300px, 1.1fr) minmax(320px, 1fr); gap: 18px; }\n"
		"@media (max-width: 900px) { .detail-grid { grid-template-columns: 1fr; } }\n"
		".preview-frame {\n"
		"  background: #070a0f; border: 1px solid var(--border); border-radius: 8px;\n"
		"  overflow: hidden; text-alig",

		"n: center;\n"
		"}\n"
		".preview-frame img { max-width: 100%; max-height: 440px; object-fit: contain; display: block; margin: 0 auto; }\n"
		".kv-section { margin-bottom: 14px; }\n"
		".kv-section h4 {\n"
		"  margin: 0 0 7px; font-size: 12px; text-transform: uppercase;\n"
		"  letter-spacing: 0.04em; color: var(--accent); border-bottom: 1px solid var(--border); padding-bottom: 4px;\n"
		"}\n"
		".kv-table { width: 100%; min-width: 0; border-collapse: collapse; font-size: 12px; }\n"
		".kv-table td { padding: 4px 6px; border-bottom: 1px solid rgba(38,52,77,0.4); }\n"
		".kv-table td:first-child { color: var(--txt-sub); width: 145px; white-space: nowrap; }\n"
		"\n"
		".cmp-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 14px; margin-bottom: 16px; }\n"
		"@media (max-width: 860px) { .cmp-grid { grid-template-columns: 1fr; } }\n"
		".cmp-col { background: var(--bg-elev); border: 1px solid var(--border); border-radius: 8px; padding: 12px; }\n"
		".delta-good { color: #4ade80; font-weight: 700; }\n"
		".delta-bad { color: #f87171; font-weight: 700; }\n"
		"\n"
		"/* Toast */\n"
		".toast-box {\n"
		"  position: fixed; right: 20px; bottom: 20px; max-width: 430px;\n"
		"  background: #162136; border: 1px solid var(--accent); color: var(--txt-main);\n"
		"  padding: 11px 15px; border-radius: 9px; box-shadow: 0 10px 28px rgba(0,0,0,0.65);\n"
		"  z-index: 200; display: none; font-size: 12.5px;\n"
		"}\n"
		".toast-box.show { display: block; }\n"
		".toast-box.warn { border-color: var(--warn); }\n"
		".toast-box.ok { border-color: var(--ok); }\n"
		"</style>\n"
		"</head>\n"
		"<body>\n"
		"<div class=\"wrap\">\n"
		"  <header class=\"topbar\">\n"
		"    <div class=\"brand\">\n"
		"      <span class=\"brand-badge\">WCW SNAPJUMP</span>\n"
		"      <h1 class=\"brand-title\" id=\"uiTitle\">Telemetry &amp; Scene Catalog</h1>\n"
		"      <div class=\"meta-pills\" id=\"metaPills\"></div>\n"
		"    </div>\n"
		"    <div class=\"top-right\">\n"
		"      <div class=\"bridge-pill\" id=\"bridgeStatusPill\">\n"
		"        <span class=\"bridge-dot\"></span>\n"
		"        <span id=\"bridgeStatusText\">Editor Offline</span>\n"
		"      </div>\n"
		"      <button type=\"button\" class=\"btn-sm\" id=\"btnProbeBridge\">Reconnect</button>\n"
		"      <button type=\"button\" class=\"btn-sm\" id=\"btnExportCsv\">CSV</button>\n"
		"      <button type=\"button\" class=\"btn-sm\" id=\"btnLangToggle\">&#x65E5;&#x672C;&#x8A9E; | EN</button>\n"
		"    </div>\n"
		"  </header>\n"
		"\n"
		"  <section class=\"kpi-grid\">\n"
		"    <div class=\"kpi-card\">\n"
		"      <div class=\"kpi-label\" id=\"lblKpiCount\">Snapshots (Shown / Total)</div>\n"
		"      <div class=\"kpi-val\" id=\"valKpiCount\">0 / 0</div>\n"
		"      <div class=\"kpi-sub\" id=\"subKpiCount\">-</div>\n"
		"    </div>\n"
		"    <div class=\"kpi-card\">\n"
		"      <div class=\"kpi-label\" id=\"lblKpiOver\">Over Frame Budget</div>\n"
		"      <div class=\"kpi-val\" id=\"valKpiOver\">0</div>\n"
		"      <div class=\"kpi-sub\" id=\"subKpiOver\">-</div>\n"
		"    </div>\n"
		"    <div class=\"kpi-card clickable\" id=\"cardWorstGpu\">\n"
		"      <div class=\"kpi-label\" id=\"lblKpiWorstGpu\">Worst GPU Time (Click to Inspect)</div>\n"
		"      <div class=\"kpi-",

		"val\" id=\"valKpiWorstGpu\">-</div>\n"
		"      <div class=\"kpi-sub\" id=\"subKpiWorstGpu\">-</div>\n"
		"    </div>\n"
		"    <div class=\"kpi-card\">\n"
		"      <div class=\"kpi-label\" id=\"lblKpiMem\">Peak Physical RAM / Texture VRAM</div>\n"
		"      <div class=\"kpi-val\" id=\"valKpiMem\">-</div>\n"
		"      <div class=\"kpi-sub\" id=\"subKpiMem\">-</div>\n"
		"    </div>\n"
		"    <div class=\"kpi-card\">\n"
		"      <div class=\"kpi-label\" id=\"lblKpiRedmine\">Redmine Linked</div>\n"
		"      <div class=\"kpi-val\" id=\"valKpiRedmine\">0</div>\n"
		"      <div class=\"kpi-sub\" id=\"subKpiRedmine\">-</div>\n"
		"    </div>\n"
		"  </section>\n"
		"\n"
		"  <section class=\"filter-panel\">\n"
		"    <div class=\"filter-row\">\n"
		"      <input type=\"text\" class=\"search-box\" id=\"inpSearch\" placeholder=\"Search Tag, Level, Sublevel, GPU, CustomTag, #Redmine...\">\n"
		"      <select id=\"selBudget\">\n"
		"        <option value=\"16.67\">60 FPS Budget (16.67 ms)</option>\n"
		"        <option value=\"33.33\">30 FPS Budget (33.33 ms)</option>\n"
		"      </select>\n"
		"      <label class=\"chip\" id=\"lblOverOnlyChip\">\n"
		"        <input type=\"checkbox\" id=\"chkOverOnly\" style=\"vertical-align:middle;margin-right:4px;\">\n"
		"        <span id=\"txtOverOnly\">Over Budget Only</span>\n"
		"      </label>\n"
		"      <select id=\"selBound\">\n"
		"        <option value=\"\">All Bottlenecks</option>\n"
		"        <option value=\"GPU\">GPU Bound</option>\n"
		"        <option value=\"GAME\">Game Bound</option>\n"
		"        <option value=\"DRAW\">Draw / RHI Bound</option>\n"
		"      </select>\n"
		"      <select id=\"selLevel\"><option value=\"\">All Levels</option></select>\n"
		"      <select id=\"selGpuPass\"><option value=\"\">All GPU Passes</option></select>\n"
		"      <select id=\"selStatus\">\n"
		"        <option value=\"\">All Status</option>\n"
		"        <option value=\"dt\">In DataTable</option>\n"
		"        <option value=\"rm_yes\">Redmine Posted</option>\n"
		"        <option value=\"rm_no\">Redmine Unposted</option>\n"
		"        <option value=\"ed_ok\">Direct Non-PIE Jumpable</option>\n"
		"      </select>\n"
		"      <button type=\"button\" class=\"btn-sm\" id=\"btnResetFilters\">Reset</button>\n"
		"    </div>\n"
		"    <div class=\"filter-row\">\n"
		"      <span class=\"filter-label\" id=\"lblPlatFilter\">Platforms:</span>\n"
		"      <div class=\"chip-group\" id=\"platChipGroup\"></div>\n"
		"    </div>\n"
		"  </section>\n"
		"\n"
		"  <section class=\"table-wrap\">\n"
		"    <table class=\"catalog-table\">\n"
		"      <thead>\n"
		"        <tr>\n"
		"          <th style=\"width:36px;text-align:center;\" id=\"thCmp\">Cmp</th>\n"
		"          <th style=\"width:126px;\" id=\"thThumb\">Preview</th>\n"
		"          <th class=\"sortable\" data-sort=\"tag\" id=\"thTag\">Tag / Timestamp</th>\n"
		"          <th class=\"sortable\" data-sort=\"platform\" id=\"thPlat\">Platform / RHI</th>\n"
		"          <th class=\"sortable\" data-sort=\"level\" id=\"thLevel\">Level (+Sublevels)</th>\n"
		"          <th class=\"sortable num-col\" data-sort=\"frame\" id=\"thFrame\">Frame / FPS</th>\n"
		"          <th class=\"sortable num-col\" data-sort=\"game\" id=\"thCpu\">Game / Draw / RHI</th>\n"
		"          <th class=\"sortable num-",

		"col\" data-sort=\"gpu\" id=\"thGpu\">GPU ms &amp; Top Pass</th>\n"
		"          <th class=\"sortable num-col\" data-sort=\"draws\" id=\"thDraws\">Draw / Prims</th>\n"
		"          <th class=\"sortable num-col\" data-sort=\"vram\" id=\"thMem\">RAM / VRAM</th>\n"
		"          <th style=\"text-align:right;width:196px;\" id=\"thAct\">Actions</th>\n"
		"        </tr>\n"
		"      </thead>\n"
		"      <tbody id=\"catalogBody\"></tbody>\n"
		"    </table>\n"
		"    <div class=\"empty-box\" id=\"emptyState\" style=\"display:none;\">No matching snapshots found.</div>\n"
		"  </section>\n"
		"</div>\n"
		"\n"
		"<div class=\"compare-bar\" id=\"compareBar\">\n"
		"  <span id=\"cmpSummaryText\" class=\"num\">Compare: 0 / 2</span>\n"
		"  <button type=\"button\" class=\"btn-primary btn-sm\" id=\"btnOpenCompare\">Compare Before / After</button>\n"
		"  <button type=\"button\" class=\"btn-sm\" id=\"btnSwapCompare\">Swap A/B</button>\n"
		"  <button type=\"button\" class=\"btn-sm\" id=\"btnClearCompare\">Clear</button>\n"
		"</div>\n"
		"\n"
		"<div class=\"modal-backdrop\" id=\"detailModal\">\n"
		"  <div class=\"modal-card\">\n"
		"    <div class=\"modal-head\">\n"
		"      <h3 class=\"modal-title\" id=\"detailModalTitle\">Snapshot Details</h3>\n"
		"      <div style=\"display:flex;gap:8px;align-items:center;\">\n"
		"        <button type=\"button\" class=\"btn-primary btn-sm\" id=\"btnModalJump\">Jump in Editor</button>\n"
		"        <button type=\"button\" class=\"btn-sm\" id=\"btnModalCopyCmd\">Copy Cmd</button>\n"
		"        <button type=\"button\" class=\"btn-sm\" id=\"btnModalClose\">Close</button>\n"
		"      </div>\n"
		"    </div>\n"
		"    <div class=\"modal-body\" id=\"detailModalBody\"></div>\n"
		"  </div>\n"
		"</div>\n"
		"\n"
		"<div class=\"modal-backdrop\" id=\"compareModal\">\n"
		"  <div class=\"modal-card\">\n"
		"    <div class=\"modal-head\">\n"
		"      <h3 class=\"modal-title\" id=\"compareModalTitle\">Before / After Same-Point Comparison</h3>\n"
		"      <div style=\"display:flex;gap:8px;\">\n"
		"        <button type=\"button\" class=\"btn-sm\" id=\"btnModalSwapCmp\">Swap Before / After</button>\n"
		"        <button type=\"button\" class=\"btn-sm\" id=\"btnCompareClose\">Close</button>\n"
		"      </div>\n"
		"    </div>\n"
		"    <div class=\"modal-body\" id=\"compareModalBody\"></div>\n"
		"  </div>\n"
		"</div>\n"
		"\n"
		"<div class=\"toast-box\" id=\"toastBox\"></div>\n"
		"\n"
		"<script src=\"./snapjump_catalog.js\"></script>\n"
		"<script>\n"
		"(function() {\n"
		"  \"use strict\";\n"
		"\n"
		"  var DATA = window.WCW_SNAPJUMP_CATALOG || {\n"
		"    schemaVersion: 1,\n"
		"    pluginVersion: \"0.3.0-beta\",\n"
		"    projectName: \"UnrealProject\",\n"
		"    generatedAtJst: \"-\",\n"
		"    bridgePortStart: 48741,\n"
		"    bridgePortEnd: 48755,\n"
		"    defaultBudgetMs: 16.67,\n"
		"    sourceMode: \"ManualExport\",\n"
		"    dataTableAssetPath: \"\",\n"
		"    items: []\n"
		"  };\n"
		"\n"
		"  var I18N = {\n"
		"    ja: {\n"
		"      title: \"\\u30c6\\u30ec\\u30e1\\u30c8\\u30ea & \\u30b9\\u30ca\\u30c3\\u30d7\\u30b7\\u30e7\\u30c3\\u30c8\\u53f0\\u5e33\",\n"
		"      probe: \"\\u518d\\u63a5\\u7d9a\",\n"
		"      bridgePie: \"Editor\\u63a5\\u7d9a\\u4e2d (PIE\\u5b9f\\u884c\\u4e2d :{port})\",\n"
		"      bridgeEd: \"Editor\\u63a5\\u7d9a\\u4e2d (\\u901a\\u5e38\\u30d3\\u30e5\\u30fc\\u30dd\\u30fc\\u30c8 :{port})\",\n"
		"      bridge",

		"Off: \"Editor\\u672a\\u63a5\\u7d9a (\\u30b3\\u30de\\u30f3\\u30c9\\u30b3\\u30d4\\u30fc\\u52d5\\u4f5c)\",\n"
		"      kpiCount: \"\\u8868\\u793a\\u4ef6\\u6570 / \\u7dcf\\u30b9\\u30ca\\u30c3\\u30d7\\u30b7\\u30e7\\u30c3\\u30c8\",\n"
		"      kpiCountSub: \"ROM DataTable\\u767b\\u9332: {dt} \\u4ef6\",\n"
		"      kpiOver: \"\\u30d5\\u30ec\\u30fc\\u30e0\\u4e88\\u7b97\\u8d85\\u904e ({budget} ms\\u8d85)\",\n"
		"      kpiOverSub: \"\\u8868\\u793a\\u4e2d\\u306e {pct}% \\u304c\\u4e88\\u7b97\\u8d85\\u904e\",\n"
		"      kpiWorst: \"\\u6700\\u5927 GPU \\u8ca0\\u8377\\u5730\\u70b9 (\\u30af\\u30ea\\u30c3\\u30af\\u3067\\u8a73\\u7d30)\",\n"
		"      kpiMem: \"\\u30d4\\u30fc\\u30af\\u7269\\u7406RAM / Texture VRAM\",\n"
		"      kpiMemSub: \"\\u6700\\u5927DrawCalls: {dc}\",\n"
		"      kpiRm: \"Redmine \\u8d77\\u7968\\u6e08\\u307f\",\n"
		"      kpiRmSub: \"\\u672a\\u8d77\\u7968: {unposted} \\u4ef6\",\n"
		"      searchPh: \"Tag\\u30fb\\u30de\\u30c3\\u30d7\\u30fbSublevel\\u30fbGPU\\u30fbCustomTag\\u30fb#Redmine\\u756a\\u53f7\\u3067\\u691c\\u7d22...\",\n"
		"      budget60: \"60 FPS \\u57fa\\u6e96 (16.67 ms)\",\n"
		"      budget30: \"30 FPS \\u57fa\\u6e96 (33.33 ms)\",\n"
		"      overOnly: \"\\u4e88\\u7b97\\u8d85\\u904e\\u306e\\u307f\",\n"
		"      boundAll: \"\\u5168\\u30dc\\u30c8\\u30eb\\u30cd\\u30c3\\u30af\",\n"
		"      boundGpu: \"GPU \\u5f8b\\u901f\",\n"
		"      boundGame: \"Game(CPU) \\u5f8b\\u901f\",\n"
		"      boundDraw: \"Draw/RHI \\u5f8b\\u901f\",\n"
		"      levelAll: \"\\u5168\\u30ec\\u30d9\\u30eb\",\n"
		"      passAll: \"\\u5168 GPU \\u30d1\\u30b9 (Top 10 \\u6a2a\\u65ad)\",\n"
		"      statusAll: \"\\u5168\\u30b9\\u30c6\\u30fc\\u30bf\\u30b9\",\n"
		"      statusDt: \"DataTable \\u767b\\u9332\\u6e08\\u307f\",\n"
		"      statusRmYes: \"Redmine \\u8d77\\u7968\\u6e08\\u307f\",\n"
		"      statusRmNo: \"Redmine \\u672a\\u8d77\\u7968\",\n"
		"      statusEdOk: \"\\u975ePIE \\u76f4\\u63a5\\u30b8\\u30e3\\u30f3\\u30d7\\u5bfe\\u5fdc\",\n"
		"      reset: \"\\u30ea\\u30bb\\u30c3\\u30c8\",\n"
		"      platLabel: \"\\u6a5f\\u7a2e:\",\n"
		"      platAll: \"\\u3059\\u3079\\u3066\",\n"
		"      thCmp: \"\\u6bd4\\u8f03\",\n"
		"      thThumb: \"\\u753b\\u50cf\",\n"
		"      thTag: \"Tag / \\u64ae\\u5f71\\u65e5\\u6642\",\n"
		"      thPlat: \"\\u6a5f\\u7a2e / RHI\",\n"
		"      thLevel: \"Level (+Sublevel)\",\n"
		"      thFrame: \"Frame / FPS\",\n"
		"      thCpu: \"Game / Draw / RHI\",\n"
		"      thGpu: \"GPU ms & \\u6700\\u91cd\\u30d1\\u30b9\",\n"
		"      thDraws: \"Draw / Prims\",\n"
		"      thMem: \"RAM / VRAM\",\n"
		"      thAct: \"\\u64cd\\u4f5c\",\n"
		"      btnDetail: \"\\u8a73\\u7d30\",\n"
		"      btnOpenModal: \"\\u62e1\\u5927\\u8868\\u793a\",\n"
		"      btnJump: \"Jump\",\n"
		"      btnJumpPieOnly: \"PIE Jump\",\n"
		"      btnCopy: \"Cmd\",\n"
		"      rowClickHint: \"\\u30af\\u30ea\\u30c3\\u30af\\u3067\\u8a73\\u7d30\\u5c55\\u958b / \\u30b5\\u30e0\\u30cd\\u30a4\\u30eb\\u3067\\u62e1\\u5927\\u8868\\u793a\",\n"
		"      empty: \"\\u6761\\u4ef6\\u306b\\u4e00\\u81f4\\u3059\\u308b\\u30b9\\u30ca\\u30c3\\u30d7\\u30b7\\u30e7\\u30c3\\u30c8\\u304c\\u3042\\u308a\\u307e\\u305b\\u3093\\u3002\",\n"
		"      cmpBar: \"\\u524d\\u5f8c\\u6bd4\\u8f03\\u30d4\\u30f3\\u7559\\u3081: {n} / 2 \\u4ef6\",\n"
		"      cmpOpen: \"2\\u5730\\u70b9\\u306e Before / After \\u6bd4\\u8f03\\u3092\\u958b\\u304f\",\n"
		"      cmpSwap: \"A/B \\u5165\\u66ff\",\n"
		"      cmpClear: \"\\u89e3\\u9664\",\n"
		"   ",

		"   cmpNeed2: \"\\u6bd4\\u8f03\\u3059\\u308b\\u306b\\u306f\\u30c6\\u30fc\\u30d6\\u30eb\\u5de6\\u7aef\\u30672\\u4ef6\\u30c1\\u30a7\\u30c3\\u30af\\u3057\\u3066\\u304f\\u3060\\u3055\\u3044\\u3002\",\n"
		"      toastCopied: \"\\u30b3\\u30f3\\u30bd\\u30fc\\u30eb\\u30b3\\u30de\\u30f3\\u30c9\\u3092\\u30b3\\u30d4\\u30fc\\u3057\\u307e\\u3057\\u305f: {cmd}\",\n"
		"      toastOfflineJump: \"Unreal Editor \\u672a\\u63a5\\u7d9a\\u306e\\u305f\\u3081\\u30b8\\u30e3\\u30f3\\u30d7\\u30b3\\u30de\\u30f3\\u30c9\\u3092\\u30b3\\u30d4\\u30fc\\u3057\\u307e\\u3057\\u305f: {cmd}\",\n"
		"      toastPieQueued: \"\\u30a2\\u30af\\u30c6\\u30a3\\u30d6\\u306a PIE \\u30bb\\u30c3\\u30b7\\u30e7\\u30f3\\u3078\\u30b8\\u30e3\\u30f3\\u30d7\\u8981\\u6c42\\u3092\\u9001\\u4fe1\\u3057\\u307e\\u3057\\u305f ({tag})\",\n"
		"      toastEdQueued: \"Editor \\u30d3\\u30e5\\u30fc\\u30dd\\u30fc\\u30c8\\u3092\\u8a72\\u5f53\\u30ed\\u30b1\\u30fc\\u30b7\\u30e7\\u30f3\\u3078\\u79fb\\u52d5\\u3057\\u3066\\u3044\\u307e\\u3059 ({tag})\",\n"
		"      toastReqPie: \"\\u975ePIE\\u76f4\\u63a5\\u30ed\\u30fc\\u30c9\\u5bfe\\u8c61\\u5916\\u306e\\u305f\\u3081 PIE \\u5b9f\\u884c\\u4e2d\\u306b\\u30b8\\u30e3\\u30f3\\u30d7\\u3057\\u3066\\u304f\\u3060\\u3055\\u3044\\uff08\\u30b3\\u30de\\u30f3\\u30c9\\u3092\\u30b3\\u30d4\\u30fc\\u3057\\u307e\\u3057\\u305f\\uff09: {msg}\",\n"
		"      toastMismatch: \"\\u5225\\u30d7\\u30ed\\u30b8\\u30a7\\u30af\\u30c8\\u306e Editor \\u304c\\u8d77\\u52d5\\u4e2d\\u3067\\u3059: {msg}\",\n"
		"      modalClose: \"\\u9589\\u3058\\u308b\",\n"
		"      modalCopyTransform: \"\\u30ab\\u30e1\\u30e9\\u5ea7\\u6a19\\u30b3\\u30d4\\u30fc\",\n"
		"      secEnv: \"\\u30d7\\u30e9\\u30c3\\u30c8\\u30d5\\u30a9\\u30fc\\u30e0\\u30fb\\u30cf\\u30fc\\u30c9\\u30a6\\u30a7\\u30a2\\u74b0\\u5883\",\n"
		"      secScene: \"\\u30ec\\u30d9\\u30eb\\u30fb\\u30b5\\u30d6\\u30ec\\u30d9\\u30eb\\u30fb\\u5ea7\\u6a19\",\n"
		"      secPerf: \"\\u30d5\\u30ec\\u30fc\\u30e0\\u30fb\\u30e1\\u30e2\\u30ea\\u8a08\\u6e2c\\u5024\",\n"
		"      secPasses: \"GPU Top 10 \\u30d1\\u30b9\\u5185\\u8a33\",\n"
		"      secCustom: \"\\u30bf\\u30a4\\u30c8\\u30eb\\u56fa\\u6709\\u30bf\\u30b0 (CustomTitleTags / JSON)\",\n"
		"      cmpTitle: \"\\u540c\\u4e00\\u5730\\u70b9 Before / After \\u30d1\\u30d5\\u30a9\\u30fc\\u30de\\u30f3\\u30b9\\u6bd4\\u8f03\",\n"
		"      cmpBefore: \"Before (A)\",\n"
		"      cmpAfter: \"After (B)\",\n"
		"      cmpPassCol: \"GPU \\u30d1\\u30b9\\u540d\"\n"
		"    },\n"
		"    en: {\n"
		"      title: \"Telemetry & Scene Catalog\",\n"
		"      probe: \"Reconnect\",\n"
		"      bridgePie: \"Editor Connected (PIE Active :{port})\",\n"
		"      bridgeEd: \"Editor Connected (Viewport :{port})\",\n"
		"      bridgeOff: \"Editor Offline (Copy Cmd Mode)\",\n"
		"      kpiCount: \"Snapshots (Shown / Total)\",\n"
		"      kpiCountSub: \"In Packaged DataTable: {dt}\",\n"
		"      kpiOver: \"Over Frame Budget (> {budget} ms)\",\n"
		"      kpiOverSub: \"{pct}% of filtered shots over budget\",\n"
		"      kpiWorst: \"Worst GPU Time (Click to Inspect)\",\n"
		"      kpiMem: \"Peak Physical RAM / Texture VRAM\",\n"
		"      kpiMemSub: \"Peak DrawCalls: {dc}\",\n"
		"      kpiRm: \"Redmine Linked\",\n"
		"      kpiRmSub: \"Unposted: {unposted}\",\n"
		"      searchPh: \"Search Tag, Level, Sublevel, GPU, CustomTag, #Redmine...\",\n"
		"      budget60: \"60 FPS",

		" Budget (16.67 ms)\",\n"
		"      budget30: \"30 FPS Budget (33.33 ms)\",\n"
		"      overOnly: \"Over Budget Only\",\n"
		"      boundAll: \"All Bottlenecks\",\n"
		"      boundGpu: \"GPU Bound\",\n"
		"      boundGame: \"Game Bound\",\n"
		"      boundDraw: \"Draw / RHI Bound\",\n"
		"      levelAll: \"All Levels\",\n"
		"      passAll: \"All GPU Passes (Top 10)\",\n"
		"      statusAll: \"All Status\",\n"
		"      statusDt: \"In DataTable\",\n"
		"      statusRmYes: \"Redmine Posted\",\n"
		"      statusRmNo: \"Redmine Unposted\",\n"
		"      statusEdOk: \"Direct Non-PIE Jumpable\",\n"
		"      reset: \"Reset\",\n"
		"      platLabel: \"Platforms:\",\n"
		"      platAll: \"All\",\n"
		"      thCmp: \"Cmp\",\n"
		"      thThumb: \"Preview\",\n"
		"      thTag: \"Tag / Timestamp\",\n"
		"      thPlat: \"Platform / RHI\",\n"
		"      thLevel: \"Level (+Sublevels)\",\n"
		"      thFrame: \"Frame / FPS\",\n"
		"      thCpu: \"Game / Draw / RHI\",\n"
		"      thGpu: \"GPU ms & Top Pass\",\n"
		"      thDraws: \"Draw / Prims\",\n"
		"      thMem: \"RAM / VRAM\",\n"
		"      thAct: \"Actions\",\n"
		"      btnDetail: \"Detail\",\n"
		"      btnOpenModal: \"Full Modal\",\n"
		"      btnJump: \"Jump\",\n"
		"      btnJumpPieOnly: \"PIE Jump\",\n"
		"      btnCopy: \"Cmd\",\n"
		"      rowClickHint: \"Click row to expand details / Click thumbnail for modal\",\n"
		"      empty: \"No matching snapshots found.\",\n"
		"      cmpBar: \"Pinned for Compare: {n} / 2\",\n"
		"      cmpOpen: \"Open Before / After Diff\",\n"
		"      cmpSwap: \"Swap A/B\",\n"
		"      cmpClear: \"Clear\",\n"
		"      cmpNeed2: \"Select 2 snapshots using the left checkboxes to compare.\",\n"
		"      toastCopied: \"Copied console command: {cmd}\",\n"
		"      toastOfflineJump: \"Unreal Editor offline; copied console command: {cmd}\",\n"
		"      toastPieQueued: \"Sent jump request to active PIE session ({tag})\",\n"
		"      toastEdQueued: \"Moving Unreal Editor viewport camera ({tag})\",\n"
		"      toastReqPie: \"Requires active PIE session (custom loader); command copied: {msg}\",\n"
		"      toastMismatch: \"Project mismatch on running Editor: {msg}\",\n"
		"      modalClose: \"Close\",\n"
		"      modalCopyTransform: \"Copy Camera Transform\",\n"
		"      secEnv: \"Platform & Hardware Environment\",\n"
		"      secScene: \"Level, Sublevels & Transform\",\n"
		"      secPerf: \"Frame & Memory Telemetry\",\n"
		"      secPasses: \"GPU Top 10 Passes\",\n"
		"      secCustom: \"Custom Title State (CustomTitleTags / JSON)\",\n"
		"      cmpTitle: \"Before / After Telemetry Comparison\",\n"
		"      cmpBefore: \"Before (A)\",\n"
		"      cmpAfter: \"After (B)\",\n"
		"      cmpPassCol: \"GPU Pass Name\"\n"
		"    }\n"
		"  };\n"
		"\n"
		"  function loadSavedLang() {\n"
		"    try {\n"
		"      var s = window.localStorage.getItem(\"wcw_report_lang\");\n"
		"      if (s === \"ja\" || s === \"en\") return s;\n"
		"    } catch (e) {}\n"
		"    var nav = (navigator.language || \"ja\").toLowerCase();\n"
		"    return nav.indexOf(\"ja\") === 0 ? \"ja\" : \"en\";\n"
		"  }\n"
		"\n"
		"  var state = {\n"
		"    lang: loadSavedLang(),\n"
		"    search: \"\",\n"
		"    budgetMs: Number(DATA.defaultBudgetMs) > 25 ? 33.33 : 16.67,\n"
		"    overOnly: false,\n"
		"    bound: \"\",\n"
		"    platform: \"\",\n"
		"    level: \"\",\n"
		"    gpuPass: \"\",\n"
		"    status: \"\",\n"
		"    sortKey: \"g",

		"pu\",\n"
		"    sortAsc: false,\n"
		"    pinnedIds: [],\n"
		"    expandedIds: {},\n"
		"    activeModalId: null,\n"
		"    bridge: { connected: false, port: 0, pie: false, project: \"\", currentLevel: \"\" },\n"
		"    lastProbeMs: 0\n"
		"  };\n"
		"\n"
		"  var itemsById = {};\n"
		"  var rawItems = Array.isArray(DATA.items) ? DATA.items : [];\n"
		"  for (var i = 0; i < rawItems.length; i++) {\n"
		"    var it = rawItems[i];\n"
		"    it._idx = i;\n"
		"    var g = Number(it.stats && it.stats.gameMs) || 0;\n"
		"    var d = Math.max(Number(it.stats && it.stats.drawMs) || 0, Number(it.stats && it.stats.rhiMs) || 0);\n"
		"    var gpu = Number(it.stats && it.stats.gpuMs) || 0;\n"
		"    if (gpu >= g && gpu >= d) it._bound = \"GPU\";\n"
		"    else if (g >= d) it._bound = \"GAME\";\n"
		"    else it._bound = \"DRAW\";\n"
		"\n"
		"    var blobParts = [\n"
		"      it.id, it.tag, it.fileName, it.levelName, it.levelPkg,\n"
		"      it.env && it.env.platform, it.env && it.env.gpu, it.env && it.env.rhi,\n"
		"      it.redmineId ? (\"#\" + it.redmineId) : \"\", it.customJson || \"\"\n"
		"    ];\n"
		"    if (Array.isArray(it.streamLevels)) blobParts.push(it.streamLevels.join(\" \"));\n"
		"    if (Array.isArray(it.gpuPasses)) {\n"
		"      for (var p = 0; p < it.gpuPasses.length; p++) blobParts.push(it.gpuPasses[p].name);\n"
		"    }\n"
		"    if (it.customTags) {\n"
		"      var cks = Object.keys(it.customTags);\n"
		"      for (var k = 0; k < cks.length; k++) blobParts.push(cks[k] + \"=\" + it.customTags[cks[k]]);\n"
		"    }\n"
		"    it._searchBlob = blobParts.join(\" \").toLowerCase();\n"
		"    itemsById[it.id] = it;\n"
		"  }\n"
		"\n"
		"  function t(key, vars) {\n"
		"    var dict = I18N[state.lang] || I18N.en;\n"
		"    var str = dict[key] || I18N.en[key] || key;\n"
		"    if (vars) {\n"
		"      var ks = Object.keys(vars);\n"
		"      for (var idx = 0; idx < ks.length; idx++) {\n"
		"        var k = ks[idx];\n"
		"        str = str.split(\"{\" + k + \"}\").join(String(vars[k]));\n"
		"      }\n"
		"    }\n"
		"    return str;\n"
		"  }\n"
		"\n"
		"  function escHtml(val) {\n"
		"    return String(val == null ? \"\" : val)\n"
		"      .replace(/&/g, \"&amp;\")\n"
		"      .replace(/</g, \"&lt;\")\n"
		"      .replace(/>/g, \"&gt;\")\n"
		"      .replace(/\"/g, \"&quot;\");\n"
		"  }\n"
		"\n"
		"  function fmtNum(v, digits) {\n"
		"    var n = Number(v);\n"
		"    if (!isFinite(n)) n = 0;\n"
		"    return n.toFixed(digits);\n"
		"  }\n"
		"\n"
		"  function fmtMsDetail(v) {\n"
		"    var n = Number(v);\n"
		"    if (!isFinite(n) || n === 0) return \"0.00\";\n"
		"    if (Math.abs(n) < 0.01) return n.toFixed(4);\n"
		"    if (Math.abs(n) < 0.1) return n.toFixed(3);\n"
		"    return n.toFixed(2);\n"
		"  }\n"
		"\n"
		"  function fmtInt(v) {\n"
		"    var n = Math.round(Number(v) || 0);\n"
		"    return n.toLocaleString(\"en-US\");\n"
		"  }\n"
		"\n"
		"  var toastTimer = null;\n"
		"  function showToast(msg, tone) {\n"
		"    var box = document.getElementById(\"toastBox\");\n"
		"    if (!box) return;\n"
		"    box.textContent = msg;\n"
		"    box.className = \"toast-box show\" + (tone ? (\" \" + tone) : \"\");\n"
		"    if (toastTimer) clearTimeout(toastTimer);\n"
		"    toastTimer = setTimeout(function() {\n"
		"      box.className = \"toast-box\";\n"
		"    }, 4200);\n"
		"  }\n"
		"\n"
		"  function copyText(text, sil",

		"ent) {\n"
		"    var ok = false;\n"
		"    if (navigator.clipboard && navigator.clipboard.writeText) {\n"
		"      navigator.clipboard.writeText(text).then(function() {\n"
		"        if (!silent) showToast(t(\"toastCopied\", { cmd: text }), \"ok\");\n"
		"      }).catch(function() {\n"
		"        fallbackCopy(text, silent);\n"
		"      });\n"
		"      return;\n"
		"    }\n"
		"    fallbackCopy(text, silent);\n"
		"    return ok;\n"
		"  }\n"
		"\n"
		"  function fallbackCopy(text, silent) {\n"
		"    var ta = document.createElement(\"textarea\");\n"
		"    ta.value = text;\n"
		"    ta.style.position = \"fixed\";\n"
		"    ta.style.left = \"-9999px\";\n"
		"    document.body.appendChild(ta);\n"
		"    ta.select();\n"
		"    try { document.execCommand(\"copy\"); } catch (e) {}\n"
		"    document.body.removeChild(ta);\n"
		"    if (!silent) showToast(t(\"toastCopied\", { cmd: text }), \"ok\");\n"
		"  }\n"
		"\n"
		"  /* JSONP Bridge Client (single-packet, works directly from file://) */\n"
		"  var jsonpSeq = 0;\n"
		"  function callBridgeJsonp(port, path, params, timeoutMs, onDone) {\n"
		"    var cbName = \"__wcw_sj_cb_\" + (++jsonpSeq) + \"_\" + Math.floor(Math.random() * 100000);\n"
		"    var finished = false;\n"
		"    var script = document.createElement(\"script\");\n"
		"    var timer = setTimeout(function() {\n"
		"      if (finished) return;\n"
		"      finished = true;\n"
		"      cleanup();\n"
		"      onDone(null, \"timeout\");\n"
		"    }, timeoutMs || 15000);\n"
		"\n"
		"    function cleanup() {\n"
		"      clearTimeout(timer);\n"
		"      try { delete window[cbName]; } catch (e) { window[cbName] = undefined; }\n"
		"      if (script.parentNode) script.parentNode.removeChild(script);\n"
		"    }\n"
		"\n"
		"    window[cbName] = function(payload) {\n"
		"      if (finished) return;\n"
		"      finished = true;\n"
		"      cleanup();\n"
		"      onDone(payload, null);\n"
		"    };\n"
		"\n"
		"    script.onerror = function() {\n"
		"      if (finished) return;\n"
		"      finished = true;\n"
		"      cleanup();\n"
		"      onDone(null, \"network_error\");\n"
		"    };\n"
		"\n"
		"    var qs = [\"cb=\" + encodeURIComponent(cbName), \"_t=\" + Date.now()];\n"
		"    var keys = Object.keys(params || {});\n"
		"    for (var i = 0; i < keys.length; i++) {\n"
		"      qs.push(encodeURIComponent(keys[i]) + \"=\" + encodeURIComponent(params[keys[i]]));\n"
		"    }\n"
		"    script.src = \"http://127.0.0.1:\" + port + path + \"?\" + qs.join(\"&\");\n"
		"    document.head.appendChild(script);\n"
		"  }\n"
		"\n"
		"  function probeBridge(force) {\n"
		"    var now = Date.now();\n"
		"    if (!force && (now - state.lastProbeMs) < 2500) return;\n"
		"    state.lastProbeMs = now;\n"
		"\n"
		"    if (state.bridge.connected && state.bridge.port > 0) {\n"
		"      callBridgeJsonp(state.bridge.port, \"/status\", { project: DATA.projectName || \"\" }, 2500, function(res) {\n"
		"        if (res && res.ok && res.projectMatch) {\n"
		"          state.bridge.pie = !!res.pie;\n"
		"          state.bridge.project = res.project || \"\";\n"
		"          state.bridge.currentLevel = res.currentLevel || \"\";\n"
		"          updateBridgeBadge();\n"
		"        } else {\n"
		"          scanAllBridgePorts();\n"
		"        }\n"
		"      });\n"
		"      return;\n"
		"    }\n"
		"    scanAllBridgePorts();\n"
		"  }\n"
		"\n"
		"  functi",

		"on scanAllBridgePorts() {\n"
		"    var pStart = Number(DATA.bridgePortStart) || 48741;\n"
		"    var pEnd = Number(DATA.bridgePortEnd) || 48755;\n"
		"    if (pEnd < pStart) pEnd = pStart;\n"
		"    var total = pEnd - pStart + 1;\n"
		"    var remaining = total;\n"
		"    var matched = false;\n"
		"\n"
		"    for (var port = pStart; port <= pEnd; port++) {\n"
		"      (function(candidatePort) {\n"
		"        callBridgeJsonp(candidatePort, \"/status\", { project: DATA.projectName || \"\" }, 2500, function(res) {\n"
		"          remaining--;\n"
		"          if (!matched && res && res.ok && res.projectMatch) {\n"
		"            matched = true;\n"
		"            state.bridge.connected = true;\n"
		"            state.bridge.port = candidatePort;\n"
		"            state.bridge.pie = !!res.pie;\n"
		"            state.bridge.project = res.project || \"\";\n"
		"            state.bridge.currentLevel = res.currentLevel || \"\";\n"
		"            updateBridgeBadge();\n"
		"          } else if (remaining <= 0 && !matched) {\n"
		"            state.bridge.connected = false;\n"
		"            state.bridge.port = 0;\n"
		"            state.bridge.pie = false;\n"
		"            updateBridgeBadge();\n"
		"          }\n"
		"        });\n"
		"      })(port);\n"
		"    }\n"
		"  }\n"
		"\n"
		"  function updateBridgeBadge() {\n"
		"    var pill = document.getElementById(\"bridgeStatusPill\");\n"
		"    var txt = document.getElementById(\"bridgeStatusText\");\n"
		"    if (!pill || !txt) return;\n"
		"    if (state.bridge.connected) {\n"
		"      if (state.bridge.pie) {\n"
		"        pill.className = \"bridge-pill pie\";\n"
		"        txt.textContent = t(\"bridgePie\", { port: state.bridge.port });\n"
		"      } else {\n"
		"        pill.className = \"bridge-pill ed\";\n"
		"        txt.textContent = t(\"bridgeEd\", { port: state.bridge.port });\n"
		"      }\n"
		"    } else {\n"
		"      pill.className = \"bridge-pill\";\n"
		"      txt.textContent = t(\"bridgeOff\");\n"
		"    }\n"
		"  }\n"
		"\n"
		"  function requestJump(item) {\n"
		"    if (!item) return;\n"
		"    if (!state.bridge.connected || state.bridge.port <= 0) {\n"
		"      copyText(item.jumpCmd, true);\n"
		"      showToast(t(\"toastOfflineJump\", { cmd: item.jumpCmd }), \"warn\");\n"
		"      return;\n"
		"    }\n"
		"\n"
		"    callBridgeJsonp(state.bridge.port, \"/jump\", { project: DATA.projectName || \"\", id: item.id }, 15000, function(res) {\n"
		"      if (!res) {\n"
		"        state.bridge.connected = false;\n"
		"        updateBridgeBadge();\n"
		"        copyText(item.jumpCmd, true);\n"
		"        showToast(t(\"toastOfflineJump\", { cmd: item.jumpCmd }), \"warn\");\n"
		"        return;\n"
		"      }\n"
		"      state.bridge.pie = !!res.pie;\n"
		"      updateBridgeBadge();\n"
		"\n"
		"      if (res.ok && res.route === \"queued_pie\") {\n"
		"        showToast(t(\"toastPieQueued\", { tag: item.tag || item.id }), \"ok\");\n"
		"      } else if (res.ok && res.route === \"queued_editor\") {\n"
		"        showToast(t(\"toastEdQueued\", { tag: item.tag || item.id }), \"ok\");\n"
		"      } else if (res.route === \"project_mismatch\") {\n"
		"        showToast(t(\"toastMismatch\", { msg: res.message || \"\" }), \"warn\");\n"
		"      } else {\n"
		"        copyText(item.jumpCmd, true);\n"
		"     ",

		"   showToast(t(\"toastReqPie\", { msg: res.message || item.jumpCmd }), \"warn\");\n"
		"      }\n"
		"    });\n"
		"  }\n"
		"\n"
		"  function getPassMs(item, passName) {\n"
		"    if (!passName || !Array.isArray(item.gpuPasses)) return -1;\n"
		"    for (var i = 0; i < item.gpuPasses.length; i++) {\n"
		"      if (item.gpuPasses[i].name === passName) return Number(item.gpuPasses[i].ms) || 0;\n"
		"    }\n"
		"    return -1;\n"
		"  }\n"
		"\n"
		"  function getFilteredAndSorted() {\n"
		"    var q = state.search.trim().toLowerCase();\n"
		"    var out = [];\n"
		"    for (var i = 0; i < rawItems.length; i++) {\n"
		"      var it = rawItems[i];\n"
		"      var frameMs = Number(it.stats && it.stats.frameMs) || 0;\n"
		"      if (state.overOnly && frameMs <= state.budgetMs) continue;\n"
		"      if (state.bound && it._bound !== state.bound) continue;\n"
		"      if (state.platform && (!it.env || it.env.platform !== state.platform)) continue;\n"
		"      if (state.level && it.levelName !== state.level) continue;\n"
		"      if (state.gpuPass && getPassMs(it, state.gpuPass) < 0) continue;\n"
		"      if (state.status === \"dt\" && !it.inDataTable) continue;\n"
		"      if (state.status === \"rm_yes\" && !(it.redmineId > 0)) continue;\n"
		"      if (state.status === \"rm_no\" && (it.redmineId > 0)) continue;\n"
		"      if (state.status === \"ed_ok\" && !it.editorJumpable) continue;\n"
		"      if (q && it._searchBlob.indexOf(q) === -1) continue;\n"
		"      out.push(it);\n"
		"    }\n"
		"\n"
		"    var dir = state.sortAsc ? 1 : -1;\n"
		"    var sk = state.sortKey;\n"
		"    out.sort(function(a, b) {\n"
		"      var va = 0, vb = 0;\n"
		"      if (sk === \"gpu\") {\n"
		"        va = state.gpuPass ? getPassMs(a, state.gpuPass) : (Number(a.stats && a.stats.gpuMs) || 0);\n"
		"        vb = state.gpuPass ? getPassMs(b, state.gpuPass) : (Number(b.stats && b.stats.gpuMs) || 0);\n"
		"      } else if (sk === \"frame\") {\n"
		"        va = Number(a.stats && a.stats.frameMs) || 0;\n"
		"        vb = Number(b.stats && b.stats.frameMs) || 0;\n"
		"      } else if (sk === \"game\") {\n"
		"        va = Number(a.stats && a.stats.gameMs) || 0;\n"
		"        vb = Number(b.stats && b.stats.gameMs) || 0;\n"
		"      } else if (sk === \"draws\") {\n"
		"        va = Number(a.stats && a.stats.drawCalls) || 0;\n"
		"        vb = Number(b.stats && b.stats.drawCalls) || 0;\n"
		"      } else if (sk === \"vram\") {\n"
		"        va = Number(a.memory && a.memory.vramMB) || Number(a.memory && a.memory.physMB) || 0;\n"
		"        vb = Number(b.memory && b.memory.vramMB) || Number(b.memory && b.memory.physMB) || 0;\n"
		"      } else if (sk === \"tag\") {\n"
		"        return dir * String(a.timestamp || a.tag).localeCompare(String(b.timestamp || b.tag));\n"
		"      } else if (sk === \"platform\") {\n"
		"        return dir * String((a.env && a.env.platform) || \"\").localeCompare(String((b.env && b.env.platform) || \"\"));\n"
		"      } else if (sk === \"level\") {\n"
		"        return dir * String(a.levelName || \"\").localeCompare(String(b.levelName || \"\"));\n"
		"      }\n"
		"      if (va === vb) return a._idx - b._idx;\n"
		"      return va < vb ? -d",

		"ir : dir;\n"
		"    });\n"
		"    return out;\n"
		"  }\n"
		"\n"
		"  function buildStaticFacets() {\n"
		"    var plats = {};\n"
		"    var levels = {};\n"
		"    var passes = {};\n"
		"    for (var i = 0; i < rawItems.length; i++) {\n"
		"      var it = rawItems[i];\n"
		"      if (it.env && it.env.platform) plats[it.env.platform] = (plats[it.env.platform] || 0) + 1;\n"
		"      if (it.levelName) levels[it.levelName] = (levels[it.levelName] || 0) + 1;\n"
		"      if (Array.isArray(it.gpuPasses)) {\n"
		"        for (var p = 0; p < it.gpuPasses.length; p++) {\n"
		"          var pn = it.gpuPasses[p].name;\n"
		"          if (pn) passes[pn] = (passes[pn] || 0) + 1;\n"
		"        }\n"
		"      }\n"
		"    }\n"
		"\n"
		"    var selLevel = document.getElementById(\"selLevel\");\n"
		"    var curLv = state.level;\n"
		"    selLevel.innerHTML = '<option value=\"\">' + escHtml(t(\"levelAll\")) + \"</option>\";\n"
		"    Object.keys(levels).sort().forEach(function(lv) {\n"
		"      var opt = document.createElement(\"option\");\n"
		"      opt.value = lv;\n"
		"      opt.textContent = lv + \" (\" + levels[lv] + \")\";\n"
		"      if (lv === curLv) opt.selected = true;\n"
		"      selLevel.appendChild(opt);\n"
		"    });\n"
		"\n"
		"    var selPass = document.getElementById(\"selGpuPass\");\n"
		"    var curPass = state.gpuPass;\n"
		"    selPass.innerHTML = '<option value=\"\">' + escHtml(t(\"passAll\")) + \"</option>\";\n"
		"    Object.keys(passes).sort().forEach(function(pn) {\n"
		"      var opt = document.createElement(\"option\");\n"
		"      opt.value = pn;\n"
		"      opt.textContent = pn + \" (\" + passes[pn] + \")\";\n"
		"      if (pn === curPass) opt.selected = true;\n"
		"      selPass.appendChild(opt);\n"
		"    });\n"
		"\n"
		"    var chipWrap = document.getElementById(\"platChipGroup\");\n"
		"    chipWrap.innerHTML = \"\";\n"
		"    var allChip = document.createElement(\"span\");\n"
		"    allChip.className = \"chip\" + (state.platform === \"\" ? \" active\" : \"\");\n"
		"    allChip.textContent = t(\"platAll\") + \" (\" + rawItems.length + \")\";\n"
		"    allChip.addEventListener(\"click\", function() { state.platform = \"\"; buildStaticFacets(); render(); });\n"
		"    chipWrap.appendChild(allChip);\n"
		"\n"
		"    Object.keys(plats).sort().forEach(function(pl) {\n"
		"      var ch = document.createElement(\"span\");\n"
		"      ch.className = \"chip\" + (state.platform === pl ? \" active\" : \"\");\n"
		"      ch.textContent = pl + \" (\" + plats[pl] + \")\";\n"
		"      ch.addEventListener(\"click\", function() {\n"
		"        state.platform = (state.platform === pl) ? \"\" : pl;\n"
		"        buildStaticFacets();\n"
		"        render();\n"
		"      });\n"
		"      chipWrap.appendChild(ch);\n"
		"    });\n"
		"  }\n"
		"\n"
		"  function applyStaticLabels() {\n"
		"    document.documentElement.lang = state.lang;\n"
		"    document.getElementById(\"uiTitle\").textContent = t(\"title\");\n"
		"    document.getElementById(\"btnProbeBridge\").textContent = t(\"probe\");\n"
		"    document.getElementById(\"inpSearch\").placeholder = t(\"searchPh\");\n"
		"    var selB = document.getElementById(\"selBudget\");\n"
		"    selB.options[0].textContent = t(\"budget60\");\n"
		"    selB.options[1].textContent = t(\"budget30\");\n"
		"    selB.value =",

		" state.budgetMs > 25 ? \"33.33\" : \"16.67\";\n"
		"    document.getElementById(\"txtOverOnly\").textContent = t(\"overOnly\");\n"
		"\n"
		"    var selBound = document.getElementById(\"selBound\");\n"
		"    selBound.options[0].textContent = t(\"boundAll\");\n"
		"    selBound.options[1].textContent = t(\"boundGpu\");\n"
		"    selBound.options[2].textContent = t(\"boundGame\");\n"
		"    selBound.options[3].textContent = t(\"boundDraw\");\n"
		"\n"
		"    var selSt = document.getElementById(\"selStatus\");\n"
		"    selSt.options[0].textContent = t(\"statusAll\");\n"
		"    selSt.options[1].textContent = t(\"statusDt\");\n"
		"    selSt.options[2].textContent = t(\"statusRmYes\");\n"
		"    selSt.options[3].textContent = t(\"statusRmNo\");\n"
		"    selSt.options[4].textContent = t(\"statusEdOk\");\n"
		"\n"
		"    document.getElementById(\"btnResetFilters\").textContent = t(\"reset\");\n"
		"    document.getElementById(\"lblPlatFilter\").textContent = t(\"platLabel\");\n"
		"    document.getElementById(\"thCmp\").textContent = t(\"thCmp\");\n"
		"    document.getElementById(\"thThumb\").textContent = t(\"thThumb\");\n"
		"    document.getElementById(\"thAct\").textContent = t(\"thAct\");\n"
		"    document.getElementById(\"emptyState\").textContent = t(\"empty\");\n"
		"    document.getElementById(\"btnOpenCompare\").textContent = t(\"cmpOpen\");\n"
		"    document.getElementById(\"btnSwapCompare\").textContent = t(\"cmpSwap\");\n"
		"    document.getElementById(\"btnClearCompare\").textContent = t(\"cmpClear\");\n"
		"    document.getElementById(\"btnModalClose\").textContent = t(\"modalClose\");\n"
		"    document.getElementById(\"btnCompareClose\").textContent = t(\"modalClose\");\n"
		"    document.getElementById(\"compareModalTitle\").textContent = t(\"cmpTitle\");\n"
		"\n"
		"    var pills = '<span class=\"pill\">Project: <strong>' + escHtml(DATA.projectName || \"-\") + \"</strong></span>\" +\n"
		"      '<span class=\"pill num\">' + escHtml(DATA.generatedAtJst || \"-\") + \"</span>\" +\n"
		"      '<span class=\"pill num\">v' + escHtml(DATA.pluginVersion || \"0.3.0-beta\") + \"</span>\";\n"
		"    if (DATA.dataTableAssetPath) {\n"
		"      pills += '<span class=\"pill pill-dt\">DT: ' + escHtml(DATA.dataTableAssetPath) + \"</span>\";\n"
		"    }\n"
		"    document.getElementById(\"metaPills\").innerHTML = pills;\n"
		"\n"
		"    updateSortHeaders();\n"
		"    updateBridgeBadge();\n"
		"    buildStaticFacets();\n"
		"  }\n"
		"\n"
		"  function updateSortHeaders() {\n"
		"    var map = {\n"
		"      thTag: [\"tag\", t(\"thTag\")],\n"
		"      thPlat: [\"platform\", t(\"thPlat\")],\n"
		"      thLevel: [\"level\", t(\"thLevel\")],\n"
		"      thFrame: [\"frame\", t(\"thFrame\")],\n"
		"      thCpu: [\"game\", t(\"thCpu\")],\n"
		"      thGpu: [\"gpu\", t(\"thGpu\")],\n"
		"      thDraws: [\"draws\", t(\"thDraws\")],\n"
		"      thMem: [\"vram\", t(\"thMem\")]\n"
		"    };\n"
		"    Object.keys(map).forEach(function(id) {\n"
		"      var el = document.getElementById(id);\n"
		"      if (!el) return;\n"
		"      var key = map[id][0];\n"
		"      var label = map[id][1];\n"
		"      if (state.sortKey === key) {\n"
		"        label += state.sortAsc ? \" \\u25b2\" : \" \\u25bc\";\n"
		"      }\n"
		"      el.textContent = label;\n"
		"    });\n"
		"  }\n"
		"\n"
		"  ",

		"function platClass(p) {\n"
		"    var s = String(p || \"\").toLowerCase();\n"
		"    if (s.indexOf(\"ps5\") >= 0) return \"ps5\";\n"
		"    if (s.indexOf(\"switch\") >= 0) return \"switch\";\n"
		"    if (s.indexOf(\"xsx\") >= 0 || s.indexOf(\"xbox\") >= 0) return \"xsx\";\n"
		"    return \"\";\n"
		"  }\n"
		"\n"
		"  function render() {\n"
		"    var list = getFilteredAndSorted();\n"
		"    var dtTotal = 0, overCnt = 0, rmCnt = 0;\n"
		"    var worstItem = null, worstGpu = -1;\n"
		"    var peakRam = 0, peakVram = 0, peakDc = 0;\n"
		"\n"
		"    for (var j = 0; j < rawItems.length; j++) {\n"
		"      if (rawItems[j].inDataTable) dtTotal++;\n"
		"    }\n"
		"    for (var i = 0; i < list.length; i++) {\n"
		"      var it = list[i];\n"
		"      var fms = Number(it.stats && it.stats.frameMs) || 0;\n"
		"      var gms = Number(it.stats && it.stats.gpuMs) || 0;\n"
		"      var ram = Number(it.memory && it.memory.physMB) || 0;\n"
		"      var vram = Number(it.memory && it.memory.vramMB) || 0;\n"
		"      var dc = Number(it.stats && it.stats.drawCalls) || 0;\n"
		"      if (fms > state.budgetMs) overCnt++;\n"
		"      if (it.redmineId > 0) rmCnt++;\n"
		"      if (gms > worstGpu) { worstGpu = gms; worstItem = it; }\n"
		"      if (ram > peakRam) peakRam = ram;\n"
		"      if (vram > peakVram) peakVram = vram;\n"
		"      if (dc > peakDc) peakDc = dc;\n"
		"    }\n"
		"\n"
		"    document.getElementById(\"lblKpiCount\").textContent = t(\"kpiCount\");\n"
		"    document.getElementById(\"valKpiCount\").textContent = list.length + \" / \" + rawItems.length;\n"
		"    document.getElementById(\"subKpiCount\").textContent = t(\"kpiCountSub\", { dt: dtTotal });\n"
		"\n"
		"    var pct = list.length > 0 ? ((overCnt * 100) / list.length).toFixed(1) : \"0.0\";\n"
		"    document.getElementById(\"lblKpiOver\").textContent = t(\"kpiOver\", { budget: state.budgetMs.toFixed(2) });\n"
		"    document.getElementById(\"valKpiOver\").textContent = String(overCnt);\n"
		"    document.getElementById(\"valKpiOver\").style.color = overCnt > 0 ? \"#f87171\" : \"#4ade80\";\n"
		"    document.getElementById(\"subKpiOver\").textContent = t(\"kpiOverSub\", { pct: pct });\n"
		"\n"
		"    document.getElementById(\"lblKpiWorstGpu\").textContent = t(\"kpiWorst\");\n"
		"    document.getElementById(\"valKpiWorstGpu\").textContent = worstItem ? (fmtNum(worstGpu, 2) + \" ms\") : \"-\";\n"
		"    document.getElementById(\"subKpiWorstGpu\").textContent = worstItem\n"
		"      ? ((worstItem.tag || worstItem.id) + \" [\" + ((worstItem.env && worstItem.env.platform) || \"-\") + \"]\")\n"
		"      : \"-\";\n"
		"    document.getElementById(\"cardWorstGpu\").onclick = function() {\n"
		"      if (worstItem) openDetailModal(worstItem.id);\n"
		"    };\n"
		"\n"
		"    document.getElementById(\"lblKpiMem\").textContent = t(\"kpiMem\");\n"
		"    document.getElementById(\"valKpiMem\").textContent = list.length > 0\n"
		"      ? (fmtNum(peakRam, 0) + \" / \" + fmtNum(peakVram, 0) + \" MB\")\n"
		"      : \"-\";\n"
		"    document.getElementById(\"subKpiMem\").textContent = t(\"kpiMemSub\", { dc: fmtInt(peakDc) });\n"
		"\n"
		"    document.getElementById(\"lblKpiRedmine\").textContent = t(\"kpiRm\");\n"
		"    document.getEleme",

		"ntById(\"valKpiRedmine\").textContent = String(rmCnt);\n"
		"    document.getElementById(\"subKpiRedmine\").textContent = t(\"kpiRmSub\", { unposted: Math.max(0, list.length - rmCnt) });\n"
		"\n"
		"    var tbody = document.getElementById(\"catalogBody\");\n"
		"    var emptyEl = document.getElementById(\"emptyState\");\n"
		"    if (list.length === 0) {\n"
		"      tbody.innerHTML = \"\";\n"
		"      emptyEl.style.display = \"block\";\n"
		"      updateCompareBar();\n"
		"      return;\n"
		"    }\n"
		"    emptyEl.style.display = \"none\";\n"
		"\n"
		"    var rowsHtml = [];\n"
		"    for (var r = 0; r < list.length; r++) {\n"
		"      var item = list[r];\n"
		"      var isPinned = state.pinnedIds.indexOf(item.id) >= 0;\n"
		"      var fmsVal = Number(item.stats && item.stats.frameMs) || 0;\n"
		"      var fpsVal = Number(item.stats && item.stats.fps) || 0;\n"
		"      var gmsVal = Number(item.stats && item.stats.gpuMs) || 0;\n"
		"      var budgetBadge = fmsVal > state.budgetMs * 1.25 ? \"b-bad\" : (fmsVal > state.budgetMs ? \"b-warn\" : \"b-ok\");\n"
		"      var boundCls = item._bound === \"GPU\" ? \"bound-gpu\" : (item._bound === \"GAME\" ? \"bound-game\" : \"bound-draw\");\n"
		"\n"
		"      var shownPass = null;\n"
		"      if (state.gpuPass && Array.isArray(item.gpuPasses)) {\n"
		"        for (var pi = 0; pi < item.gpuPasses.length; pi++) {\n"
		"          if (item.gpuPasses[pi].name === state.gpuPass) { shownPass = item.gpuPasses[pi]; break; }\n"
		"        }\n"
		"      }\n"
		"      if (!shownPass && Array.isArray(item.gpuPasses) && item.gpuPasses.length > 0) {\n"
		"        shownPass = item.gpuPasses[0];\n"
		"      }\n"
		"      var passPct = shownPass ? Math.min(100, Math.max(0, Number(shownPass.pct) || 0)) : 0;\n"
		"\n"
		"      var imgSrc = item.thumbRel || item.fullRel || \"\";\n"
		"      var subCount = Array.isArray(item.streamLevels) ? item.streamLevels.length : 0;\n"
		"      var dtBadge = item.inDataTable ? '<span class=\"badge b-dt\">DT</span>' : \"\";\n"
		"      var rmBadge = item.redmineId > 0\n"
		"        ? (item.redmineUrl\n"
		"            ? '<a class=\"badge b-rm\" href=\"' + escHtml(item.redmineUrl) + '\" target=\"_blank\" rel=\"noopener\">#' + item.redmineId + \"</a>\"\n"
		"            : '<span class=\"badge b-rm\">#' + item.redmineId + \"</span>\")\n"
		"        : \"\";\n"
		"\n"
		"      var canDirectNonPie = !!item.editorJumpable;\n"
		"      var jumpBtnCls = (!state.bridge.connected || state.bridge.pie || canDirectNonPie) ? \"btn-primary btn-sm\" : \"btn-warn btn-sm\";\n"
		"      var jumpLabel = (!state.bridge.pie && state.bridge.connected && !canDirectNonPie) ? t(\"btnJumpPieOnly\") : t(\"btnJump\");\n"
		"      var isExpanded = !!state.expandedIds[item.id];\n"
		"      var rowClasses = [\"catalog-row\"];\n"
		"      if (isPinned) rowClasses.push(\"pinned-row\");\n"
		"      if (isExpanded) rowClasses.push(\"expanded-row\");\n"
		"\n"
		"      rowsHtml.push(\n"
		"        '<tr class=\"' + rowClasses.join(\" \") + '\" data-id=\"' + escHtml(item.id) + '\" title=\"' + escHtml(t(\"rowClickHint\")) + '\">' +\n"
		"        '<td style=\"text-align:center;\" class=\"no-row-toggle\"><input type=\"checkbox\" cl",

		"ass=\"chk-pin\" data-id=\"' + escHtml(item.id) + '\"' + (isPinned ? \" checked\" : \"\") + \"></td>\" +\n"
		"        '<td><div class=\"thumb-box act-modal\" data-id=\"' + escHtml(item.id) + '\">' +\n"
		"          (imgSrc\n"
		"            ? '<img loading=\"lazy\" decoding=\"async\" src=\"' + escHtml(imgSrc) + '\" data-fallback=\"' + escHtml(item.fullRel || \"\") + '\" alt=\"\">'\n"
		"            : '<span class=\"thumb-fallback\">No Image</span>') +\n"
		"        \"</div></td>\" +\n"
		"        \"<td>\" +\n"
		"          '<div><span class=\"row-caret\">' + (isExpanded ? \"\\u25bc\" : \"\\u25b6\") + '</span><span class=\"tag-title\">' + escHtml(item.tag || item.id) + \"</span>\" + dtBadge + rmBadge + \"</div>\" +\n"
		"          '<div class=\"sub-line num\">' + escHtml(item.timestamp || \"-\") + \"</div>\" +\n"
		"        \"</td>\" +\n"
		"        \"<td>\" +\n"
		"          '<div><span class=\"badge b-plat ' + platClass(item.env && item.env.platform) + '\">' + escHtml((item.env && item.env.platform) || \"-\") + \"</span> \" +\n"
		"          '<span class=\"num\" style=\"font-size:11.5px;color:var(--txt-sub);\">' + escHtml((item.env && item.env.rhi) || \"\") + \"</span></div>\" +\n"
		"          '<div class=\"sub-line\">' + escHtml((item.env && item.env.res) || \"\") + (item.env && item.env.gpu ? (\" \\u00b7 \" + escHtml(item.env.gpu)) : \"\") + \"</div>\" +\n"
		"        \"</td>\" +\n"
		"        \"<td>\" +\n"
		"          '<div style=\"font-weight:600;\">' + escHtml(item.levelName || \"-\") + \"</div>\" +\n"
		"          '<div class=\"sub-line\">' + (subCount > 0 ? (\"+\" + subCount + \" Sublevels\") : escHtml(item.levelPkg || \"-\")) + \"</div>\" +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"num-col\">' +\n"
		"          '<div><span class=\"badge ' + budgetBadge + '\">' + fmtNum(fmsVal, 2) + \" ms</span>\" +\n"
		"          '<span class=\"bound-tag ' + boundCls + '\">' + item._bound + \"</span></div>\" +\n"
		"          '<div class=\"sub-line num\">' + fmtNum(fpsVal, 1) + \" FPS</div>\" +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"num-col num\">' +\n"
		"          \"<div>G \" + fmtNum(item.stats && item.stats.gameMs, 2) + \" / D \" + fmtNum(item.stats && item.stats.drawMs, 2) + \"</div>\" +\n"
		"          '<div class=\"sub-line num\">RHI ' + fmtNum(item.stats && item.stats.rhiMs, 2) + \" ms</div>\" +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"num-col\">' +\n"
		"          '<div class=\"num\" style=\"font-weight:700;\">' + fmtNum(gmsVal, 2) + \" ms</div>\" +\n"
		"          (shownPass\n"
		"            ? '<div class=\"sub-line gpu-pass-sub\" title=\"' + escHtml(shownPass.name) + '\">' + escHtml(shownPass.name) + \" (\" + fmtNum(shownPass.ms, 2) + \"ms)</div>\" +\n"
		"              '<div class=\"pass-bar-wrap\" style=\"margin-left:auto;\"><div class=\"pass-bar-fill\" style=\"width:' + passPct.toFixed(1) + '%;\"></div></div>'\n"
		"            : '<div class=\"sub-line\">-</div>') +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"num-col num\">' +\n"
		"          \"<div>\" + fmtInt(item.stats && item.stats.drawCalls) + \"</div>\" +\n"
		"          '<div class=\"sub-line num\">' + fmtInt(item.stats &",

		"& item.stats.primitives) + \" tris</div>\" +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"num-col num\">' +\n"
		"          \"<div>\" + fmtNum(item.memory && item.memory.physMB, 0) + \" MB</div>\" +\n"
		"          '<div class=\"sub-line num\">VRAM ' + fmtNum(item.memory && item.memory.vramMB, 0) + \" MB</div>\" +\n"
		"        \"</td>\" +\n"
		"        '<td class=\"no-row-toggle\">' +\n"
		"          '<div class=\"act-group\">' +\n"
		"            '<button type=\"button\" class=\"btn-sm act-modal\" data-id=\"' + escHtml(item.id) + '\">' + escHtml(t(\"btnDetail\")) + \"</button>\" +\n"
		"            '<button type=\"button\" class=\"' + jumpBtnCls + ' act-jump\" data-id=\"' + escHtml(item.id) + '\">' + escHtml(jumpLabel) + \"</button>\" +\n"
		"            '<button type=\"button\" class=\"btn-sm act-copy\" data-id=\"' + escHtml(item.id) + '\">' + escHtml(t(\"btnCopy\")) + \"</button>\" +\n"
		"          \"</div>\" +\n"
		"        \"</td>\" +\n"
		"        \"</tr>\"\n"
		"      );\n"
		"\n"
		"      if (isExpanded) {\n"
		"        rowsHtml.push(\n"
		"          '<tr class=\"lazy-detail-row\" data-detail-for=\"' + escHtml(item.id) + '\">' +\n"
		"            '<td colspan=\"11\" class=\"lazy-detail-cell\">' + buildDetailContentHtml(item, true) + \"</td>\" +\n"
		"          \"</tr>\"\n"
		"        );\n"
		"      }\n"
		"    }\n"
		"    tbody.innerHTML = rowsHtml.join(\"\");\n"
		"    bindFallbackImages(tbody);\n"
		"    updateCompareBar();\n"
		"  }\n"
		"\n"
		"  function bindFallbackImages(container) {\n"
		"    if (!container || !container.querySelectorAll) return;\n"
		"    var imgs = container.querySelectorAll(\"img\");\n"
		"    for (var m = 0; m < imgs.length; m++) {\n"
		"      imgs[m].addEventListener(\"error\", function() {\n"
		"        var fb = this.getAttribute(\"data-fallback\");\n"
		"        if (fb && this.getAttribute(\"src\") !== fb) {\n"
		"          this.setAttribute(\"src\", fb);\n"
		"          this.removeAttribute(\"data-fallback\");\n"
		"        } else if (this.parentNode) {\n"
		"          this.parentNode.innerHTML = '<span class=\"thumb-fallback\">No Preview</span>';\n"
		"        }\n"
		"      });\n"
		"    }\n"
		"  }\n"
		"\n"
		"  function formatCameraTransformString(it) {\n"
		"    return \"X=\" + fmtNum(it.camPos && it.camPos[0], 1) + \" Y=\" + fmtNum(it.camPos && it.camPos[1], 1) + \" Z=\" + fmtNum(it.camPos && it.camPos[2], 1) +\n"
		"      \" | P=\" + fmtNum(it.camRot && it.camRot[0], 1) + \" Y=\" + fmtNum(it.camRot && it.camRot[1], 1) + \" R=\" + fmtNum(it.camRot && it.camRot[2], 1) +\n"
		"      \" | FOV=\" + fmtNum(it.fov, 1);\n"
		"  }\n"
		"\n"
		"  function buildDetailContentHtml(it, isInline) {\n"
		"    var primaryImg = it.fullRel || it.thumbRel || \"\";\n"
		"    var fallbackImg = it.thumbRel || \"\";\n"
		"    var subCount = Array.isArray(it.streamLevels) ? it.streamLevels.length : 0;\n"
		"    var subHtml = subCount > 0\n"
		"      ? '<div class=\"sublevel-scroll\">' + it.streamLevels.map(function(s) { return '<span class=\"badge b-plat\" style=\"margin:2px;\">' + escHtml(s) + \"</span>\"; }).join(\" \") + \"</div>\"\n"
		"      : '<span style=\"color:var(--txt-dim);\">None (0)</span>';\n"
		"\n"
		"    var passRows = \"\";\n"
		"    if (Array.isArray(it.gpuPasses) &",

		"& it.gpuPasses.length > 0) {\n"
		"      for (var i = 0; i < it.gpuPasses.length; i++) {\n"
		"        var p = it.gpuPasses[i];\n"
		"        var w = Math.min(100, Math.max(1, Number(p.pct) || 0));\n"
		"        passRows += \"<tr>\" +\n"
		"          '<td class=\"num\" style=\"width:36px;\">#' + (i + 1) + \"</td>\" +\n"
		"          \"<td>\" + escHtml(p.name) + '<div class=\"pass-bar-wrap\" style=\"width:100%;\"><div class=\"pass-bar-fill\" style=\"width:' + w.toFixed(1) + '%;\"></div></div></td>' +\n"
		"          '<td class=\"num\" style=\"text-align:right;white-space:nowrap;\">' + fmtNum(p.ms, 2) + \" ms (\" + fmtNum(p.pct, 1) + \"%)</td>\" +\n"
		"          \"</tr>\";\n"
		"      }\n"
		"    } else {\n"
		"      passRows = '<tr><td colspan=\"3\" style=\"color:var(--txt-dim);\">-</td></tr>';\n"
		"    }\n"
		"\n"
		"    var customRows = \"\";\n"
		"    var cKeys = it.customTags ? Object.keys(it.customTags) : [];\n"
		"    for (var k = 0; k < cKeys.length; k++) {\n"
		"      customRows += \"<tr><td>\" + escHtml(cKeys[k]) + '</td><td class=\"num\">' + escHtml(it.customTags[cKeys[k]]) + \"</td></tr>\";\n"
		"    }\n"
		"    if (it.customJson) {\n"
		"      try {\n"
		"        var parsedJson = JSON.parse(it.customJson);\n"
		"        if (parsedJson && typeof parsedJson === \"object\" && !Array.isArray(parsedJson)) {\n"
		"          var jKeys = Object.keys(parsedJson);\n"
		"          for (var jk = 0; jk < jKeys.length; jk++) {\n"
		"            var jVal = parsedJson[jKeys[jk]];\n"
		"            var jStr = (jVal !== null && typeof jVal === \"object\") ? JSON.stringify(jVal) : String(jVal);\n"
		"            customRows += \"<tr><td>JSON.\" + escHtml(jKeys[jk]) + '</td><td class=\"num\">' + escHtml(jStr) + \"</td></tr>\";\n"
		"          }\n"
		"        }\n"
		"      } catch (e) {}\n"
		"      customRows += \"<tr><td>CustomJsonPayload</td><td class=\\\"num\\\" style=\\\"word-break:break-all;color:var(--txt-sub);\\\">\" + escHtml(it.customJson) + \"</td></tr>\";\n"
		"    }\n"
		"    if (!customRows) customRows = '<tr><td colspan=\"2\" style=\"color:var(--txt-dim);\">-</td></tr>';\n"
		"\n"
		"    var camStr = formatCameraTransformString(it);\n"
		"    var chrStr = \"X=\" + fmtNum(it.charPos && it.charPos[0], 1) + \" Y=\" + fmtNum(it.charPos && it.charPos[1], 1) + \" Z=\" + fmtNum(it.charPos && it.charPos[2], 1) +\n"
		"      \" | P=\" + fmtNum(it.charRot && it.charRot[0], 1) + \" Y=\" + fmtNum(it.charRot && it.charRot[1], 1) + \" R=\" + fmtNum(it.charRot && it.charRot[2], 1);\n"
		"    var ctrlStr = it.ctrlRot\n"
		"      ? (\"P=\" + fmtNum(it.ctrlRot[0], 1) + \" Y=\" + fmtNum(it.ctrlRot[1], 1) + \" R=\" + fmtNum(it.ctrlRot[2], 1))\n"
		"      : \"-\";\n"
		"\n"
		"    var imgStyle = isInline ? 'style=\"max-height:260px;cursor:zoom-in;\" class=\"act-modal\" data-id=\"' + escHtml(it.id) + '\"' : \"\";\n"
		"\n"
		"    return (\n"
		"      '<div class=\"detail-grid\">' +\n"
		"        \"<div>\" +\n"
		"          '<div class=\"preview-frame\">' +\n"
		"            (primaryImg\n"
		"              ? '<img src=\"' + escHtml(primaryImg) + '\" data-fallback=\"' + escHtml(fallbackImg) + '\" ' + imgStyle + ' alt=\"\">'\n"
		"              : '<div style=\"padding",

		":48px;color:var(--txt-dim);\">No Screenshot</div>') +\n"
		"          \"</div>\" +\n"
		"          '<div style=\"margin-top:10px;display:flex;gap:8px;flex-wrap:wrap;align-items:center;\">' +\n"
		"            '<span class=\"pill num\">' + escHtml(it.fileName || it.id) + \"</span>\" +\n"
		"            (it.redmineId > 0 && it.redmineUrl ? '<a class=\"badge b-rm\" href=\"' + escHtml(it.redmineUrl) + '\" target=\"_blank\" rel=\"noopener\">Redmine #' + it.redmineId + \"</a>\" : \"\") +\n"
		"            '<button type=\"button\" class=\"btn-sm act-copy-cam\" data-id=\"' + escHtml(it.id) + '\">' + escHtml(t(\"modalCopyTransform\")) + \"</button>\" +\n"
		"            (isInline ? '<button type=\"button\" class=\"btn-sm act-modal\" data-id=\"' + escHtml(it.id) + '\">' + escHtml(t(\"btnOpenModal\")) + \"</button>\" : \"\") +\n"
		"          \"</div>\" +\n"
		"          '<div class=\"kv-section\" style=\"margin-top:14px;\"><h4>' + escHtml(t(\"secPasses\")) + '</h4><table class=\"kv-table\">' + passRows + \"</table></div>\" +\n"
		"          '<div class=\"kv-section\"><h4>' + escHtml(t(\"secCustom\")) + '</h4><table class=\"kv-table\">' + customRows + \"</table></div>\" +\n"
		"        \"</div>\" +\n"
		"        \"<div>\" +\n"
		"          '<div class=\"kv-section\"><h4>' + escHtml(t(\"secEnv\")) + '</h4><table class=\"kv-table\">' +\n"
		"            \"<tr><td>Platform / Build</td><td>\" + escHtml((it.env && it.env.platform) || \"-\") + \" / \" + escHtml((it.env && it.env.build) || \"-\") + \"</td></tr>\" +\n"
		"            \"<tr><td>RHI / Resolution</td><td class=\\\"num\\\">\" + escHtml((it.env && it.env.rhi) || \"-\") + \" \\u00b7 \" + escHtml((it.env && it.env.res) || \"-\") + \"</td></tr>\" +\n"
		"            \"<tr><td>GPU / Driver</td><td>\" + escHtml((it.env && it.env.gpu) || \"-\") + (it.env && it.env.driver ? (\" (\" + escHtml(it.env.driver) + \")\") : \"\") + \"</td></tr>\" +\n"
		"            \"<tr><td>CPU</td><td>\" + escHtml((it.env && it.env.cpu) || \"-\") + \"</td></tr>\" +\n"
		"          \"</table></div>\" +\n"
		"          '<div class=\"kv-section\"><h4>' + escHtml(t(\"secPerf\")) + '</h4><table class=\"kv-table\">' +\n"
		"            \"<tr><td>Frame / FPS</td><td class=\\\"num\\\">\" + fmtNum(it.stats && it.stats.frameMs, 2) + \" ms (\" + fmtNum(it.stats && it.stats.fps, 2) + \" FPS) [\" + it._bound + \"]</td></tr>\" +\n"
		"            \"<tr><td>Game / Draw / RHI</td><td class=\\\"num\\\">\" + fmtMsDetail(it.stats && it.stats.gameMs) + \" / \" + fmtMsDetail(it.stats && it.stats.drawMs) + \" / \" + fmtMsDetail(it.stats && it.stats.rhiMs) + \" ms</td></tr>\" +\n"
		"            \"<tr><td>GPU Time</td><td class=\\\"num\\\" style=\\\"font-weight:700;\\\">\" + fmtMsDetail(it.stats && it.stats.gpuMs) + \" ms</td></tr>\" +\n"
		"            \"<tr><td>DrawCalls / Prims</td><td class=\\\"num\\\">\" + fmtInt(it.stats && it.stats.drawCalls) + \" / \" + fmtInt(it.stats && it.stats.primitives) + \"</td></tr>\" +\n"
		"            \"<tr><td>Physical RAM</td><td class=\\\"num\\\">\" + fmtNum(it.memory && it.memory.physMB, 1) + \" MB (Peak \" + fmtNum(it.memory &",

		"& it.memory.peakPhysMB, 1) + \" MB)</td></tr>\" +\n"
		"            \"<tr><td>Virtual / Avail RAM</td><td class=\\\"num\\\">\" + fmtNum(it.memory && it.memory.virtMB, 1) + \" MB / Avail \" + fmtNum(it.memory && it.memory.availMB, 1) + \" MB</td></tr>\" +\n"
		"            \"<tr><td>Texture / RT VRAM</td><td class=\\\"num\\\">\" + fmtNum(it.memory && it.memory.vramMB, 1) + \" MB / \" + fmtNum(it.memory && it.memory.rtMB, 1) + \" MB</td></tr>\" +\n"
		"          \"</table></div>\" +\n"
		"          '<div class=\"kv-section\"><h4>' + escHtml(t(\"secScene\")) + '</h4><table class=\"kv-table\">' +\n"
		"            \"<tr><td>Level Package</td><td class=\\\"num\\\">\" + escHtml(it.levelPkg || it.levelName || \"-\") + \"</td></tr>\" +\n"
		"            \"<tr><td>Non-PIE Jump</td><td>\" + (it.editorJumpable ? \"OK (.umap verified)\" : (\"PIE Recommended (\" + escHtml(it.editorJumpNote || \"Custom Loader\") + \")\")) + \"</td></tr>\" +\n"
		"            \"<tr><td>Camera</td><td class=\\\"num\\\">\" + escHtml(camStr) + \"</td></tr>\" +\n"
		"            \"<tr><td>Character</td><td class=\\\"num\\\">\" + escHtml(chrStr) + \"</td></tr>\" +\n"
		"            \"<tr><td>Control Rotation</td><td class=\\\"num\\\">\" + escHtml(ctrlStr) + \"</td></tr>\" +\n"
		"            \"<tr><td>Sublevels (\" + subCount + \")</td><td>\" + subHtml + \"</td></tr>\" +\n"
		"            \"<tr><td>Console Cmd</td><td class=\\\"num\\\" style=\\\"word-break:break-all;\\\">\" + escHtml(it.jumpCmd || \"-\") + \"</td></tr>\" +\n"
		"          \"</table></div>\" +\n"
		"        \"</div>\" +\n"
		"      \"</div>\"\n"
		"    );\n"
		"  }\n"
		"\n"
		"  function toggleRowExpand(id) {\n"
		"    if (!id || !itemsById[id]) return;\n"
		"    if (state.expandedIds[id]) delete state.expandedIds[id];\n"
		"    else state.expandedIds[id] = true;\n"
		"    render();\n"
		"  }\n"
		"\n"
		"  function togglePin(id, checked) {\n"
		"    var idx = state.pinnedIds.indexOf(id);\n"
		"    if (checked && idx === -1) {\n"
		"      if (state.pinnedIds.length >= 2) state.pinnedIds.shift();\n"
		"      state.pinnedIds.push(id);\n"
		"    } else if (!checked && idx >= 0) {\n"
		"      state.pinnedIds.splice(idx, 1);\n"
		"    }\n"
		"    render();\n"
		"  }\n"
		"\n"
		"  function updateCompareBar() {\n"
		"    var bar = document.getElementById(\"compareBar\");\n"
		"    var txt = document.getElementById(\"cmpSummaryText\");\n"
		"    if (state.pinnedIds.length > 0) {\n"
		"      bar.className = \"compare-bar show\";\n"
		"      txt.textContent = t(\"cmpBar\", { n: state.pinnedIds.length });\n"
		"    } else {\n"
		"      bar.className = \"compare-bar\";\n"
		"    }\n"
		"  }\n"
		"\n"
		"  function openDetailModal(id) {\n"
		"    var it = itemsById[id];\n"
		"    if (!it) return;\n"
		"    state.activeModalId = id;\n"
		"    document.getElementById(\"detailModalTitle\").textContent = (it.tag || it.id) + \" \\u2014 \" + (it.levelName || \"-\");\n"
		"\n"
		"    var body = document.getElementById(\"detailModalBody\");\n"
		"    body.innerHTML = buildDetailContentHtml(it, false);\n"
		"    bindFallbackImages(body);\n"
		"    var copyCamBtn = body.querySelector ? body.querySelector(\".act-copy-cam\") : null;\n"
		"    if (copyCamBtn) {\n"
		"      copyCamBtn.addEventListener(\"clic",

		"k\", function() { copyText(formatCameraTransformString(it), false); });\n"
		"    }\n"
		"    document.getElementById(\"detailModal\").className = \"modal-backdrop open\";\n"
		"  }\n"
		"\n"
		"  function fmtDelta(beforeVal, afterVal, digits, unit, lowerIsBetter) {\n"
		"    var b = Number(beforeVal) || 0;\n"
		"    var a = Number(afterVal) || 0;\n"
		"    var d = a - b;\n"
		"    var sign = d > 0 ? \"+\" : \"\";\n"
		"    var pct = b > 0.001 ? (\" (\" + sign + ((d * 100) / b).toFixed(1) + \"%)\") : \"\";\n"
		"    var cls = Math.abs(d) < 0.005 ? \"\" : ((lowerIsBetter ? d < 0 : d > 0) ? \"delta-good\" : \"delta-bad\");\n"
		"    return '<span class=\"num ' + cls + '\">' + sign + d.toFixed(digits) + \" \" + unit + pct + \"</span>\";\n"
		"  }\n"
		"\n"
		"  function openCompareModal() {\n"
		"    if (state.pinnedIds.length < 2) {\n"
		"      showToast(t(\"cmpNeed2\"), \"warn\");\n"
		"      return;\n"
		"    }\n"
		"    var a = itemsById[state.pinnedIds[0]];\n"
		"    var b = itemsById[state.pinnedIds[1]];\n"
		"    if (!a || !b) return;\n"
		"\n"
		"    var passMap = {};\n"
		"    var order = [];\n"
		"    function collect(it, slot) {\n"
		"      if (!Array.isArray(it.gpuPasses)) return;\n"
		"      for (var i = 0; i < it.gpuPasses.length; i++) {\n"
		"        var pn = it.gpuPasses[i].name;\n"
		"        if (!passMap[pn]) { passMap[pn] = { a: 0, b: 0 }; order.push(pn); }\n"
		"        passMap[pn][slot] = Number(it.gpuPasses[i].ms) || 0;\n"
		"      }\n"
		"    }\n"
		"    collect(a, \"a\");\n"
		"    collect(b, \"b\");\n"
		"    order.sort(function(x, y) {\n"
		"      return Math.max(passMap[y].a, passMap[y].b) - Math.max(passMap[x].a, passMap[x].b);\n"
		"    });\n"
		"\n"
		"    var passDiffRows = \"\";\n"
		"    for (var i = 0; i < order.length; i++) {\n"
		"      var nm = order[i];\n"
		"      passDiffRows += \"<tr>\" +\n"
		"        \"<td>\" + escHtml(nm) + \"</td>\" +\n"
		"        '<td class=\"num\" style=\"text-align:right;\">' + fmtNum(passMap[nm].a, 2) + \" ms</td>\" +\n"
		"        '<td class=\"num\" style=\"text-align:right;\">' + fmtNum(passMap[nm].b, 2) + \" ms</td>\" +\n"
		"        '<td style=\"text-align:right;\">' + fmtDelta(passMap[nm].a, passMap[nm].b, 2, \"ms\", true) + \"</td>\" +\n"
		"        \"</tr>\";\n"
		"    }\n"
		"\n"
		"    function cardHtml(label, it) {\n"
		"      var img = it.fullRel || it.thumbRel || \"\";\n"
		"      return '<div class=\"cmp-col\">' +\n"
		"        '<div style=\"font-weight:700;margin-bottom:6px;color:var(--accent);\">' + escHtml(label) + \": \" + escHtml(it.tag || it.id) +\n"
		"        ' <span class=\"badge b-plat\">' + escHtml((it.env && it.env.platform) || \"-\") + \"</span></div>\" +\n"
		"        '<div class=\"preview-frame\" style=\"margin-bottom:8px;\">' +\n"
		"          (img ? '<img src=\"' + escHtml(img) + '\" data-fb=\"' + escHtml(it.thumbRel || \"\") + '\" style=\"max-height:240px;\" alt=\"\">' : '<div style=\"padding:36px;\">No Image</div>') +\n"
		"        \"</div>\" +\n"
		"        '<div class=\"sub-line num\">' + escHtml(it.levelName || \"-\") + \" \\u00b7 \" + escHtml(it.timestamp || \"-\") + \"</div>\" +\n"
		"      \"</div>\";\n"
		"    }\n"
		"\n"
		"    var body = document.getElementById(\"compareModalBody\");\n"
		"    body.innerHTML =\n"
		"      '<div class=\"cm",

		"p-grid\">' + cardHtml(t(\"cmpBefore\"), a) + cardHtml(t(\"cmpAfter\"), b) + \"</div>\" +\n"
		"      '<table class=\"kv-table\" style=\"margin-bottom:16px;\">' +\n"
		"        \"<thead><tr><th>Metric</th><th style=\\\"text-align:right;\\\">\" + escHtml(t(\"cmpBefore\")) + \"</th><th style=\\\"text-align:right;\\\">\" + escHtml(t(\"cmpAfter\")) + \"</th><th style=\\\"text-align:right;\\\">Delta (After - Before)</th></tr></thead>\" +\n"
		"        \"<tbody>\" +\n"
		"          \"<tr><td>Frame Time</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.stats && a.stats.frameMs, 2) + \" ms</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.stats && b.stats.frameMs, 2) + \" ms</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.frameMs, b.stats && b.stats.frameMs, 2, \"ms\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>GPU Time</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.stats && a.stats.gpuMs, 2) + \" ms</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.stats && b.stats.gpuMs, 2) + \" ms</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.gpuMs, b.stats && b.stats.gpuMs, 2, \"ms\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>Game Thread</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.stats && a.stats.gameMs, 2) + \" ms</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.stats && b.stats.gameMs, 2) + \" ms</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.gameMs, b.stats && b.stats.gameMs, 2, \"ms\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>Draw Thread</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.stats && a.stats.drawMs, 2) + \" ms</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.stats && b.stats.drawMs, 2) + \" ms</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.drawMs, b.stats && b.stats.drawMs, 2, \"ms\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>DrawCalls</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtInt(a.stats && a.stats.drawCalls) + \"</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtInt(b.stats && b.stats.drawCalls) + \"</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.drawCalls, b.stats && b.stats.drawCalls, 0, \"\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>Primitives</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtInt(a.stats && a.stats.primitives) + \"</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtInt(b.stats && b.stats.primitives) + \"</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.stats && a.stats.primitives, b.stats && b.stats.primitives, 0, \"\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>Physical RAM</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.memory && a.memory.physMB, 1) + \" MB</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.memory && b.memory.physMB, 1)",

		" + \" MB</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.memory && a.memory.physMB, b.memory && b.memory.physMB, 1, \"MB\", true) + \"</td></tr>\" +\n"
		"          \"<tr><td>Texture VRAM</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(a.memory && a.memory.vramMB, 1) + \" MB</td><td class=\\\"num\\\" style=\\\"text-align:right;\\\">\" + fmtNum(b.memory && b.memory.vramMB, 1) + \" MB</td><td style=\\\"text-align:right;\\\">\" + fmtDelta(a.memory && a.memory.vramMB, b.memory && b.memory.vramMB, 1, \"MB\", true) + \"</td></tr>\" +\n"
		"        \"</tbody>\" +\n"
		"      \"</table>\" +\n"
		"      '<div class=\"kv-section\"><h4>' + escHtml(t(\"secPasses\")) + '</h4><table class=\"kv-table\">' +\n"
		"        \"<thead><tr><th>\" + escHtml(t(\"cmpPassCol\")) + \"</th><th style=\\\"text-align:right;\\\">Before</th><th style=\\\"text-align:right;\\\">After</th><th style=\\\"text-align:right;\\\">Delta</th></tr></thead>\" +\n"
		"        \"<tbody>\" + passDiffRows + \"</tbody>\" +\n"
		"      \"</table></div>\";\n"
		"\n"
		"    var cImgs = body.querySelectorAll(\"img\");\n"
		"    for (var ci = 0; ci < cImgs.length; ci++) {\n"
		"      cImgs[ci].addEventListener(\"error\", function() {\n"
		"        var fb = this.getAttribute(\"data-fb\");\n"
		"        if (fb && this.getAttribute(\"src\") !== fb) this.setAttribute(\"src\", fb);\n"
		"      });\n"
		"    }\n"
		"    document.getElementById(\"compareModal\").className = \"modal-backdrop open\";\n"
		"  }\n"
		"\n"
		"  function exportFilteredCsv() {\n"
		"    var list = getFilteredAndSorted();\n"
		"    var headers = [\"Id\",\"Tag\",\"Timestamp\",\"Platform\",\"RHI\",\"Resolution\",\"GPU\",\"Level\",\"LevelPackage\",\"SublevelCount\",\"FPS\",\"FrameMs\",\"GameMs\",\"DrawMs\",\"GpuMs\",\"RhiMs\",\"Bound\",\"TopGpuPass\",\"TopGpuPassMs\",\"DrawCalls\",\"Primitives\",\"PhysRamMB\",\"TexVramMB\",\"InDataTable\",\"RedmineIssueId\",\"JumpCommand\"];\n"
		"    function csvCell(v) {\n"
		"      var s = String(v == null ? \"\" : v);\n"
		"      if (s.indexOf('\"') >= 0 || s.indexOf(\",\") >= 0 || s.indexOf(\"\\n\") >= 0) {\n"
		"        return '\"' + s.replace(/\"/g, '\"\"') + '\"';\n"
		"      }\n"
		"      return s;\n"
		"    }\n"
		"    var lines = [headers.join(\",\")];\n"
		"    for (var i = 0; i < list.length; i++) {\n"
		"      var it = list[i];\n"
		"      var topP = (Array.isArray(it.gpuPasses) && it.gpuPasses.length > 0) ? it.gpuPasses[0] : null;\n"
		"      lines.push([\n"
		"        it.id, it.tag, it.timestamp,\n"
		"        it.env && it.env.platform, it.env && it.env.rhi, it.env && it.env.res, it.env && it.env.gpu,\n"
		"        it.levelName, it.levelPkg, Array.isArray(it.streamLevels) ? it.streamLevels.length : 0,\n"
		"        fmtNum(it.stats && it.stats.fps, 2), fmtNum(it.stats && it.stats.frameMs, 2),\n"
		"        fmtNum(it.stats && it.stats.gameMs, 2), fmtNum(it.stats && it.stats.drawMs, 2),\n"
		"        fmtNum(it.stats && it.stats.gpuMs, 2), fmtNum(it.stats && it.stats.rhiMs, 2),\n"
		"        it._bound, topP ? topP.name : \"\", topP ? fmtNum(topP.ms, 2) : \"\",\n"
		"        Number(it.stats && it.stats.drawCalls) || 0, Number(it.stats && it.stats.primitives) || 0",

		",\n"
		"        fmtNum(it.memory && it.memory.physMB, 1), fmtNum(it.memory && it.memory.vramMB, 1),\n"
		"        it.inDataTable ? 1 : 0, it.redmineId || 0, it.jumpCmd\n"
		"      ].map(csvCell).join(\",\"));\n"
		"    }\n"
		"    var blob = new Blob([\"\\uFEFF\" + lines.join(\"\\r\\n\")], { type: \"text/csv;charset=utf-8\" });\n"
		"    var url = URL.createObjectURL(blob);\n"
		"    var a = document.createElement(\"a\");\n"
		"    a.href = url;\n"
		"    a.download = (DATA.projectName || \"WcwSnapJump\") + \"_Catalog.csv\";\n"
		"    document.body.appendChild(a);\n"
		"    a.click();\n"
		"    document.body.removeChild(a);\n"
		"    setTimeout(function() { URL.revokeObjectURL(url); }, 1000);\n"
		"  }\n"
		"\n"
		"  /* Event Bindings */\n"
		"  document.getElementById(\"btnLangToggle\").addEventListener(\"click\", function() {\n"
		"    state.lang = state.lang === \"ja\" ? \"en\" : \"ja\";\n"
		"    try { window.localStorage.setItem(\"wcw_report_lang\", state.lang); } catch (e) {}\n"
		"    applyStaticLabels();\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"btnProbeBridge\").addEventListener(\"click\", function() {\n"
		"    state.bridge.connected = false;\n"
		"    probeBridge(true);\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"btnExportCsv\").addEventListener(\"click\", exportFilteredCsv);\n"
		"\n"
		"  document.getElementById(\"inpSearch\").addEventListener(\"input\", function() {\n"
		"    state.search = this.value || \"\";\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"selBudget\").addEventListener(\"change\", function() {\n"
		"    state.budgetMs = Number(this.value) || 16.67;\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"chkOverOnly\").addEventListener(\"change\", function() {\n"
		"    state.overOnly = !!this.checked;\n"
		"    document.getElementById(\"lblOverOnlyChip\").className = \"chip\" + (state.overOnly ? \" active\" : \"\");\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"selBound\").addEventListener(\"change\", function() {\n"
		"    state.bound = this.value || \"\";\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"selLevel\").addEventListener(\"change\", function() {\n"
		"    state.level = this.value || \"\";\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"selGpuPass\").addEventListener(\"change\", function() {\n"
		"    state.gpuPass = this.value || \"\";\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"selStatus\").addEventListener(\"change\", function() {\n"
		"    state.status = this.value || \"\";\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"btnResetFilters\").addEventListener(\"click\", function() {\n"
		"    state.search = \"\";\n"
		"    state.overOnly = false;\n"
		"    state.bound = \"\";\n"
		"    state.platform = \"\";\n"
		"    state.level = \"\";\n"
		"    state.gpuPass = \"\";\n"
		"    state.status = \"\";\n"
		"    document.getElementById(\"inpSearch\").value = \"\";\n"
		"    document.getElementById(\"chkOverOnly\").checked = false;\n"
		"    document.getElementById(\"lblOverOnlyChip\").className = \"chip\";\n"
		"    document.getElementById(\"selBound\").value = \"\";\n"
		"    document.getElementById(\"selLevel\").value = \"\";\n"
		"    document.getElementById(\"selGpuPass\").value = \"\";",

		"\n"
		"    document.getElementById(\"selStatus\").value = \"\";\n"
		"    buildStaticFacets();\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  var ths = document.querySelectorAll(\"thead th.sortable\");\n"
		"  for (var ti = 0; ti < ths.length; ti++) {\n"
		"    ths[ti].addEventListener(\"click\", function() {\n"
		"      var k = this.getAttribute(\"data-sort\");\n"
		"      if (state.sortKey === k) {\n"
		"        state.sortAsc = !state.sortAsc;\n"
		"      } else {\n"
		"        state.sortKey = k;\n"
		"        state.sortAsc = (k === \"tag\" || k === \"platform\" || k === \"level\");\n"
		"      }\n"
		"      updateSortHeaders();\n"
		"      render();\n"
		"    });\n"
		"  }\n"
		"\n"
		"  document.getElementById(\"catalogBody\").addEventListener(\"click\", function(ev) {\n"
		"    var tEl = ev.target;\n"
		"    while (tEl && tEl !== this) {\n"
		"      var tag = (tEl.tagName || \"\").toUpperCase();\n"
		"      if (tag === \"A\" || (tag === \"INPUT\" && tEl.classList && tEl.classList.contains(\"chk-pin\"))) {\n"
		"        return;\n"
		"      }\n"
		"      var id = tEl.getAttribute && tEl.getAttribute(\"data-id\");\n"
		"      if (tEl.classList && tEl.classList.contains(\"act-jump\") && id) {\n"
		"        requestJump(itemsById[id]);\n"
		"        return;\n"
		"      }\n"
		"      if (tEl.classList && tEl.classList.contains(\"act-copy\") && id) {\n"
		"        var it = itemsById[id];\n"
		"        if (it) copyText(it.jumpCmd, false);\n"
		"        return;\n"
		"      }\n"
		"      if (tEl.classList && tEl.classList.contains(\"act-copy-cam\") && id) {\n"
		"        var camIt = itemsById[id];\n"
		"        if (camIt) copyText(formatCameraTransformString(camIt), false);\n"
		"        return;\n"
		"      }\n"
		"      if (tEl.classList && tEl.classList.contains(\"act-modal\") && id) {\n"
		"        openDetailModal(id);\n"
		"        return;\n"
		"      }\n"
		"      if (tEl.classList && tEl.classList.contains(\"no-row-toggle\")) {\n"
		"        return;\n"
		"      }\n"
		"      if (tEl.classList && tEl.classList.contains(\"catalog-row\") && id) {\n"
		"        toggleRowExpand(id);\n"
		"        return;\n"
		"      }\n"
		"      tEl = tEl.parentNode;\n"
		"    }\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"catalogBody\").addEventListener(\"change\", function(ev) {\n"
		"    var el = ev.target;\n"
		"    if (el && el.classList && el.classList.contains(\"chk-pin\")) {\n"
		"      togglePin(el.getAttribute(\"data-id\"), !!el.checked);\n"
		"    }\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"btnOpenCompare\").addEventListener(\"click\", openCompareModal);\n"
		"  document.getElementById(\"btnSwapCompare\").addEventListener(\"click\", function() {\n"
		"    if (state.pinnedIds.length === 2) {\n"
		"      state.pinnedIds.reverse();\n"
		"      render();\n"
		"    }\n"
		"  });\n"
		"  document.getElementById(\"btnModalSwapCmp\").addEventListener(\"click\", function() {\n"
		"    if (state.pinnedIds.length === 2) {\n"
		"      state.pinnedIds.reverse();\n"
		"      openCompareModal();\n"
		"      render();\n"
		"    }\n"
		"  });\n"
		"  document.getElementById(\"btnClearCompare\").addEventListener(\"click\", function() {\n"
		"    state.pinnedIds = [];\n"
		"    render();\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"btnModalClose\").addEventListener(\"click\", function() {\n"
		"    document.getElementByI",

		"d(\"detailModal\").className = \"modal-backdrop\";\n"
		"  });\n"
		"  document.getElementById(\"btnCompareClose\").addEventListener(\"click\", function() {\n"
		"    document.getElementById(\"compareModal\").className = \"modal-backdrop\";\n"
		"  });\n"
		"  document.getElementById(\"btnModalJump\").addEventListener(\"click\", function() {\n"
		"    if (state.activeModalId && itemsById[state.activeModalId]) requestJump(itemsById[state.activeModalId]);\n"
		"  });\n"
		"  document.getElementById(\"btnModalCopyCmd\").addEventListener(\"click\", function() {\n"
		"    if (state.activeModalId && itemsById[state.activeModalId]) copyText(itemsById[state.activeModalId].jumpCmd, false);\n"
		"  });\n"
		"\n"
		"  document.getElementById(\"detailModal\").addEventListener(\"click\", function(ev) {\n"
		"    if (ev.target === this) this.className = \"modal-backdrop\";\n"
		"  });\n"
		"  document.getElementById(\"compareModal\").addEventListener(\"click\", function(ev) {\n"
		"    if (ev.target === this) this.className = \"modal-backdrop\";\n"
		"  });\n"
		"  window.addEventListener(\"keydown\", function(ev) {\n"
		"    if (ev.key === \"Escape\") {\n"
		"      document.getElementById(\"detailModal\").className = \"modal-backdrop\";\n"
		"      document.getElementById(\"compareModal\").className = \"modal-backdrop\";\n"
		"    }\n"
		"  });\n"
		"  window.addEventListener(\"focus\", function() {\n"
		"    probeBridge(false);\n"
		"  });\n"
		"\n"
		"  applyStaticLabels();\n"
		"  render();\n"
		"  probeBridge(true);\n"
		"})();\n"
		"</script>\n"
		"</body>\n"
		"</html>\n"
	};
}

FWcwSnapJumpHtmlExportResult FWcwSnapJumpHtmlExporter::ExportCatalog(
	const TArray<FWcwSnapJumpData>& InSnapshots,
	const FWcwSnapJumpHtmlExportOptions& InOptions)
{
	using namespace WcwSnapJumpReportStandard;

	FWcwSnapJumpHtmlExportResult Result;

	const FString OutputDir = InOptions.OutputDirectory.TrimStartAndEnd().IsEmpty()
		? UWcwSnapJumpEditorSettings::GetResolvedHtmlReportDirectory()
		: FPaths::ConvertRelativePathToFull(InOptions.OutputDirectory);

	IFileManager::Get().MakeDirectory(*OutputDir, true);
	if (InOptions.bGenerateJpegThumbnails)
	{
		IFileManager::Get().MakeDirectory(*(OutputDir / TEXT("thumbs")), true);
	}
	if (InOptions.bBundleFullResPngs)
	{
		IFileManager::Get().MakeDirectory(*(OutputDir / TEXT("images")), true);
	}

	const UWcwSnapJumpEditorSettings* EditorSettings = GetDefault<UWcwSnapJumpEditorSettings>();
	const int32 PortStart = EditorSettings ? FMath::Clamp(EditorSettings->BridgePortRangeStart, 1024, 65535) : 48741;
	const int32 PortEnd = EditorSettings ? FMath::Clamp(FMath::Max(EditorSettings->BridgePortRangeEnd, PortStart), 1024, 65535) : 48755;

	FString Js;
	Js.Reserve(FMath::Max(16384, InSnapshots.Num() * 1400));
	Js += TEXT("window.WCW_SNAPJUMP_CATALOG = {\n");
	Js += TEXT("  \"schemaVersion\": 1,\n");
	const FString PluginVersionStamp = WcwSnapJumpReportStandard::GetPluginVersionStamp();
	Js += TEXT("  \"pluginVersion\": ");
	FWcwReportJsWriter::AppendQuotedString(Js, PluginVersionStamp);
	Js += TEXT(",\n");
	Js += TEXT("  \"projectName\": ");
	FWcwReportJsWriter::AppendQuotedString(Js, FApp::GetProjectName());
	Js += TEXT(",\n  \"generatedAtJst\": ");
	FWcwReportJsWriter::AppendQuotedString(Js, FormatCurrentJstTimestamp());
	Js += FString::Printf(TEXT(",\n  \"bridgePortStart\": %d,\n  \"bridgePortEnd\": %d,\n  \"defaultBudgetMs\": %s,\n  \"sourceMode\": "),
		PortStart,
		PortEnd,
		*FWcwReportJsWriter::SafeFloat(InOptions.DefaultFrameBudgetMs, 2));
	FWcwReportJsWriter::AppendQuotedString(Js, InOptions.SourceMode);
	Js += TEXT(",\n  \"dataTableAssetPath\": ");
	FWcwReportJsWriter::AppendQuotedString(Js, InOptions.LinkedDataTablePackagePath);
	Js += TEXT(",\n  \"items\": [\n");

	for (int32 i = 0; i < InSnapshots.Num(); ++i)
	{
		const FWcwSnapJumpData& Snap = InSnapshots[i];
		const FString CanonicalId = FWcwSnapJumpEditorBridge::MakeCanonicalSnapshotId(Snap, i);
		const FString SafeFileStem = SanitizeFileStem(CanonicalId);

		FString ResolvedPngFullPath;
		if (!Snap.SourceFilePath.IsEmpty())
		{
			if (!UWcwSnapJumpLibrary::ResolveSnapshotFilePath(Snap.SourceFilePath, ResolvedPngFullPath))
			{
				ResolvedPngFullPath = FPaths::IsRelative(Snap.SourceFilePath)
					? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Snap.SourceFilePath)
					: Snap.SourceFilePath;
			}
		}

		const FString CleanPngFileName = !ResolvedPngFullPath.IsEmpty()
			? FPaths::GetCleanFilename(ResolvedPngFullPath)
			: (CanonicalId + TEXT(".png"));

		FString ThumbRelPath;
		if (InOptions.bGenerateJpegThumbnails && !ResolvedPngFullPath.IsEmpty() && IFileManager::Get().FileExists(*ResolvedPngFullPath))
		{
			const FString ThumbRel = FString::Printf(TEXT("thumbs/%s.jpg"), *SafeFileStem);
			const FString ThumbFull = OutputDir / ThumbRel;
			bool bReused = false;
			if (GenerateOrReuseJpegThumbnail(ResolvedPngFullPath, ThumbFull, bReused))
			{
				ThumbRelPath = ThumbRel;
				if (bReused)
				{
					++Result.ReusedThumbnailCount;
				}
				else
				{
					++Result.GeneratedThumbnailCount;
				}
			}
		}

		FString FullRelPath;
		if (!ResolvedPngFullPath.IsEmpty() && IFileManager::Get().FileExists(*ResolvedPngFullPath))
		{
			if (InOptions.bBundleFullResPngs)
			{
				const FString BundledRel = FString::Printf(TEXT("images/%s"), *CleanPngFileName);
				const FString BundledFull = OutputDir / BundledRel;
				if (!IFileManager::Get().FileExists(*BundledFull) ||
				    IFileManager::Get().GetTimeStamp(*BundledFull) < IFileManager::Get().GetTimeStamp(*ResolvedPngFullPath))
				{
					IFileManager::Get().Copy(*BundledFull, *ResolvedPngFullPath, true, true);
				}
				FullRelPath = BundledRel;
			}
			else
			{
				FullRelPath = ComputeRelativeWebPath(OutputDir, ResolvedPngFullPath);
			}
		}
		if (ThumbRelPath.IsEmpty())
		{
			ThumbRelPath = FullRelPath;
		}

		int32 PostedRedmineId = 0;
		FString PostedRedmineUrl;
		FString PostedAt;
		if (!ResolvedPngFullPath.IsEmpty())
		{
			FWcwRedmineClient::ReadPostedIssueFromSidecar(ResolvedPngFullPath, PostedRedmineId, PostedRedmineUrl, PostedAt);
		}
		if (PostedRedmineId > 0 && PostedRedmineUrl.IsEmpty())
		{
			if (const UWcwSnapJumpRedmineSettings* RmSettings = GetDefault<UWcwSnapJumpRedmineSettings>())
			{
				const FString BaseUrl = RmSettings->GetNormalizedBaseUrl();
				if (!BaseUrl.IsEmpty())
				{
					PostedRedmineUrl = FString::Printf(TEXT("%s/issues/%d"), *BaseUrl, PostedRedmineId);
				}
			}
		}

		FString NonPieNote;
		const bool bNonPieJumpable = EvaluateNonPieJumpableForCatalog(Snap, NonPieNote);
		const bool bInDataTable =
			InOptions.DataTableSnapIds.Contains(CanonicalId.ToLower()) ||
			InOptions.DataTableSnapIds.Contains(CleanPngFileName.ToLower());

		const FString NormLevelPkg = UWcwSnapJumpLibrary::NormalizeLevelPackagePath(
			!Snap.LevelPackageName.IsEmpty() ? Snap.LevelPackageName : Snap.LevelName);
		const FString ShortLevel = !Snap.LevelName.IsEmpty()
			? UWcwSnapJumpLibrary::NormalizeLevelPackagePath(Snap.LevelName)
			: FPackageName::GetShortName(NormLevelPkg);

		const FString JumpCmd = FString::Printf(TEXT("Wcw.SnapJump.JumpFile \"%s\""), *CleanPngFileName);

		if (i > 0)
		{
			Js += TEXT(",\n");
		}

		Js += TEXT("    {\"id\":");
		FWcwReportJsWriter::AppendQuotedString(Js, CanonicalId);
		Js += TEXT(",\"tag\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.CaptureTag);
		Js += TEXT(",\"timestamp\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Timestamp);
		Js += TEXT(",\"fileName\":");
		FWcwReportJsWriter::AppendQuotedString(Js, CleanPngFileName);
		Js += TEXT(",\"jumpCmd\":");
		FWcwReportJsWriter::AppendQuotedString(Js, JumpCmd);
		Js += TEXT(",\"thumbRel\":");
		FWcwReportJsWriter::AppendQuotedString(Js, ThumbRelPath);
		Js += TEXT(",\"fullRel\":");
		FWcwReportJsWriter::AppendQuotedString(Js, FullRelPath);
		Js += FString::Printf(TEXT(",\"inDataTable\":%s,\"redmineId\":%d,\"redmineUrl\":"),
			bInDataTable ? TEXT("true") : TEXT("false"),
			PostedRedmineId);
		FWcwReportJsWriter::AppendQuotedString(Js, PostedRedmineUrl);
		Js += FString::Printf(TEXT(",\"editorJumpable\":%s,\"editorJumpNote\":"),
			bNonPieJumpable ? TEXT("true") : TEXT("false"));
		FWcwReportJsWriter::AppendQuotedString(Js, NonPieNote);

		Js += TEXT(",\"levelName\":");
		FWcwReportJsWriter::AppendQuotedString(Js, ShortLevel);
		Js += TEXT(",\"levelPkg\":");
		FWcwReportJsWriter::AppendQuotedString(Js, NormLevelPkg);

		// StreamLevels
		Js += TEXT(",\"streamLevels\":[");
		for (int32 s = 0; s < Snap.LoadedStreamingLevels.Num(); ++s)
		{
			if (s > 0) Js += TEXT(",");
			FWcwReportJsWriter::AppendQuotedString(Js, UWcwSnapJumpLibrary::NormalizeLevelPackagePath(Snap.LoadedStreamingLevels[s]));
		}
		Js += TEXT("]");

		// Transforms
		Js += FString::Printf(TEXT(",\"charPos\":[%s,%s,%s],\"charRot\":[%s,%s,%s],\"ctrlRot\":[%s,%s,%s],\"camPos\":[%s,%s,%s],\"camRot\":[%s,%s,%s],\"fov\":%s"),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterLocation.X, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterLocation.Y, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterLocation.Z, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterRotation.Pitch, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterRotation.Yaw, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CharacterRotation.Roll, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.ControlRotation.Pitch, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.ControlRotation.Yaw, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.ControlRotation.Roll, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraLocation.X, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraLocation.Y, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraLocation.Z, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraRotation.Pitch, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraRotation.Yaw, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraRotation.Roll, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.CameraFOV, 1));

		// Environment
		Js += TEXT(",\"env\":{\"platform\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.PlatformName);
		Js += TEXT(",\"build\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.BuildEnvironment);
		Js += TEXT(",\"gpu\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.GpuAdapterName);
		Js += TEXT(",\"driver\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.GpuDriverVersion);
		Js += TEXT(",\"cpu\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.CpuBrand);
		Js += TEXT(",\"rhi\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.RhiName);
		Js += TEXT(",\"res\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.Environment.ViewportResolution);
		Js += TEXT("}");

		// Stats & Memory
		Js += FString::Printf(
			TEXT(",\"stats\":{\"fps\":%s,\"frameMs\":%s,\"gameMs\":%s,\"drawMs\":%s,\"gpuMs\":%s,\"rhiMs\":%s,\"drawCalls\":%d,\"primitives\":%d}"),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.FPS, 2),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.FrameTimeMs, 2),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.GameThreadTimeMs, 2),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.RenderThreadTimeMs, 2),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.GpuTimeMs, 2),
			*FWcwReportJsWriter::SafeFloat(Snap.Stats.RhiThreadTimeMs, 2),
			FMath::Max(0, Snap.Stats.DrawCalls),
			FMath::Max(0, Snap.Stats.PrimitivesDrawn));

		Js += FString::Printf(
			TEXT(",\"memory\":{\"physMB\":%s,\"peakPhysMB\":%s,\"virtMB\":%s,\"availMB\":%s,\"vramMB\":%s,\"rtMB\":%s}"),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.UsedPhysicalMemoryMB, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.PeakPhysicalMemoryMB, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.UsedVirtualMemoryMB, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.AvailablePhysicalMemoryMB, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.TextureMemoryUsedMB, 1),
			*FWcwReportJsWriter::SafeFloat(Snap.Memory.RenderTargetMemoryUsedMB, 1));

		// GPU Top Passes
		Js += TEXT(",\"gpuPasses\":[");
		for (int32 p = 0; p < Snap.GpuTop10Passes.Num(); ++p)
		{
			if (p > 0) Js += TEXT(",");
			const FWcwGpuPassEntry& Pass = Snap.GpuTop10Passes[p];
			Js += TEXT("{\"name\":");
			FWcwReportJsWriter::AppendQuotedString(Js, Pass.PassName);
			Js += FString::Printf(TEXT(",\"ms\":%s,\"pct\":%s}"),
				*FWcwReportJsWriter::SafeFloat(Pass.DurationMs, 2),
				*FWcwReportJsWriter::SafeFloat(Pass.PercentageOfFrame, 1));
		}
		Js += TEXT("]");

		// CustomTitleTags
		Js += TEXT(",\"customTags\":{");
		bool bFirstTag = true;
		for (const TPair<FString, FString>& Pair : Snap.CustomTitleTags)
		{
			if (!bFirstTag) Js += TEXT(",");
			bFirstTag = false;
			FWcwReportJsWriter::AppendQuotedString(Js, Pair.Key);
			Js += TEXT(":");
			FWcwReportJsWriter::AppendQuotedString(Js, Pair.Value);
		}
		Js += TEXT("},\"customJson\":");
		FWcwReportJsWriter::AppendQuotedString(Js, Snap.CustomJsonPayload);
		Js += TEXT("}");
	}

	Js += TEXT("\n  ]\n};\n");

	Result.JsDataFilePath = OutputDir / TEXT("snapjump_catalog.js");
	Result.HtmlFilePath = OutputDir / TEXT("index.html");

	if (!FWcwAtomicReportFile::WriteStringUtf8BomlessAtomic(Result.JsDataFilePath, Js, Result.ErrorMessage))
	{
		return Result;
	}

	FString HtmlText;
	HtmlText.Reserve(81920);
	for (const ANSICHAR* Chunk : GStandaloneCatalogHtmlChunks)
	{
		if (Chunk)
		{
			HtmlText += UTF8_TO_TCHAR(Chunk);
		}
	}
	HtmlText.ReplaceInline(TEXT("0.3.0-beta"), *PluginVersionStamp);

	if (!FWcwAtomicReportFile::WriteStringUtf8BomlessAtomic(Result.HtmlFilePath, HtmlText, Result.ErrorMessage))
	{
		return Result;
	}

	Result.bSuccess = true;
	Result.ExportedSnapshotCount = InSnapshots.Num();

	UE_LOG(LogWcwSnapJump, Log, TEXT("Exported WcwSnapJump HTML Catalog (%d snapshots, %d new thumbs, %d cached thumbs) -> %s"),
		Result.ExportedSnapshotCount,
		Result.GeneratedThumbnailCount,
		Result.ReusedThumbnailCount,
		*Result.HtmlFilePath);

	if (InOptions.bOpenInBrowser)
	{
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*Result.HtmlFilePath);
	}

	return Result;
}

FWcwSnapJumpHtmlExportResult FWcwSnapJumpHtmlExporter::ExportFromCurrentProjectState(
	const TArray<FWcwSnapJumpData>* OptionalPreScannedSnapshots,
	const FString& InSourceMode,
	const FString& InLinkedDataTablePath,
	bool bOpenBrowser)
{
	const UWcwSnapJumpEditorSettings* EditorSettings = GetDefault<UWcwSnapJumpEditorSettings>();
	const UWcwSnapJumpSettings* RuntimeSettings = GetDefault<UWcwSnapJumpSettings>();

	FWcwSnapJumpHtmlExportOptions Options;
	Options.OutputDirectory = UWcwSnapJumpEditorSettings::GetResolvedHtmlReportDirectory();
	Options.SourceMode = InSourceMode.IsEmpty() ? TEXT("ManualExport") : InSourceMode;
	Options.LinkedDataTablePackagePath = InLinkedDataTablePath;
	Options.bGenerateJpegThumbnails = !EditorSettings || EditorSettings->bGenerateJpegThumbnails;
	Options.bBundleFullResPngs = EditorSettings && EditorSettings->bBundleFullResPngsInReport;
	Options.bOpenInBrowser = bOpenBrowser;
	Options.DefaultFrameBudgetMs = EditorSettings ? EditorSettings->DefaultFrameBudgetMs : 16.67f;

	TArray<FWcwSnapJumpTableRow> DtRows;
	if (RuntimeSettings && RuntimeSettings->DefaultSnapJumpDataTable.IsValid())
	{
		if (UDataTable* DT = Cast<UDataTable>(RuntimeSettings->DefaultSnapJumpDataTable.TryLoad()))
		{
			if (Options.LinkedDataTablePackagePath.IsEmpty() && DT->GetOutermost())
			{
				Options.LinkedDataTablePackagePath = DT->GetOutermost()->GetName();
			}
			DtRows = UWcwSnapJumpLibrary::GetResolvedRowsFromDataTable(DT);
			for (int32 i = 0; i < DtRows.Num(); ++i)
			{
				const FString RowId = FWcwSnapJumpEditorBridge::MakeCanonicalSnapshotId(DtRows[i].CachedSnapData, i).ToLower();
				Options.DataTableSnapIds.Add(RowId);
				if (!DtRows[i].ScreenshotFilePath.IsEmpty())
				{
					Options.DataTableSnapIds.Add(FPaths::GetCleanFilename(DtRows[i].ScreenshotFilePath).ToLower());
				}
			}
		}
	}

	TArray<FWcwSnapJumpData> EffectiveSnapshots;
	if (OptionalPreScannedSnapshots && OptionalPreScannedSnapshots->Num() > 0)
	{
		EffectiveSnapshots = *OptionalPreScannedSnapshots;
	}
	else
	{
		EffectiveSnapshots = UWcwSnapJumpLibrary::ScanSnapDirectory();
	}

	// Merge any DataTable rows whose raw Saved/ PNGs are no longer present on local disk so catalog remains complete.
	TSet<FString> ExistingIds;
	for (int32 i = 0; i < EffectiveSnapshots.Num(); ++i)
	{
		ExistingIds.Add(FWcwSnapJumpEditorBridge::MakeCanonicalSnapshotId(EffectiveSnapshots[i], i).ToLower());
	}
	for (int32 i = 0; i < DtRows.Num(); ++i)
	{
		const FString DtId = FWcwSnapJumpEditorBridge::MakeCanonicalSnapshotId(DtRows[i].CachedSnapData, i).ToLower();
		if (!ExistingIds.Contains(DtId))
		{
			ExistingIds.Add(DtId);
			EffectiveSnapshots.Add(DtRows[i].CachedSnapData);
		}
	}

	return ExportCatalog(EffectiveSnapshots, Options);
}
