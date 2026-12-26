// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#include "WcwSnapJumpEditorSettings.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

UWcwSnapJumpEditorSettings::UWcwSnapJumpEditorSettings()
{
	CategoryName = TEXT("Extension");
	SectionName = TEXT("WcwSnapJumpHtmlBridge");
}

FString UWcwSnapJumpEditorSettings::GetResolvedHtmlReportDirectory()
{
	const UWcwSnapJumpEditorSettings* Settings = GetDefault<UWcwSnapJumpEditorSettings>();
	FString RelDir = (Settings && !Settings->HtmlReportDirectoryRelative.TrimStartAndEnd().IsEmpty())
		? Settings->HtmlReportDirectoryRelative.TrimStartAndEnd()
		: TEXT("WcwSnapJumpReport");

	while (RelDir.StartsWith(TEXT("/")) || RelDir.StartsWith(TEXT("\\")))
	{
		RelDir.RightChopInline(1);
	}
	if (RelDir.IsEmpty())
	{
		RelDir = TEXT("WcwSnapJumpReport");
	}

	const FString FullDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / RelDir);
	IFileManager::Get().MakeDirectory(*FullDir, true);
	return FullDir;
}
