// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#include "WcwSnapJumpEditorModule.h"
#include "SWcwSnapJumpEditorPanel.h"
#include "WcwSnapJumpEditorBridge.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "ToolMenus.h"

static const FName WcwSnapJumpTabName("WcwSnapJumpViewer");

#define LOCTEXT_NAMESPACE "FWcwSnapJumpEditorModule"

FWcwSnapJumpEditorModule* FWcwSnapJumpEditorModule::GetPtr()
{
	return FModuleManager::GetModulePtr<FWcwSnapJumpEditorModule>(TEXT("WcwSnapJumpEditor"));
}

void FWcwSnapJumpEditorModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		WcwSnapJumpTabName,
		FOnSpawnTab::CreateRaw(this, &FWcwSnapJumpEditorModule::OnSpawnPluginTab))
		.SetDisplayName(LOCTEXT("WcwSnapJumpTabTitle", "Wcw SnapJump Viewer"))
		.SetTooltipText(LOCTEXT("WcwSnapJumpTooltipText", "Inspect embedded performance stats, GPU Top 10 passes, custom event/cutscene state, export Standalone HTML Catalog, and jump from Wcw snapshots."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory())
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FWcwSnapJumpEditorModule::RegisterMenus));

	EditorBridge = MakeUnique<FWcwSnapJumpEditorBridge>();
	EditorBridge->Startup();
}

void FWcwSnapJumpEditorModule::ShutdownModule()
{
	if (EditorBridge.IsValid())
	{
		EditorBridge->Shutdown();
		EditorBridge.Reset();
	}

	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(WcwSnapJumpTabName);
}

TSharedRef<SDockTab> FWcwSnapJumpEditorModule::OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SWcwSnapJumpEditorPanel)
		];
}

void FWcwSnapJumpEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	if (UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools"))
	{
		FToolMenuSection& Section = Menu->FindOrAddSection("WcwTools", LOCTEXT("WcwToolsSectionLabel", "WCW Tools"));
		Section.AddMenuEntry(
			"OpenWcwSnapJumpViewer",
			LOCTEXT("OpenWcwSnapJumpViewerLabel", "Wcw SnapJump Viewer"),
			LOCTEXT("OpenWcwSnapJumpViewerTooltip", "Open the Wcw SnapJump visual snapshot & telemetry viewer tab."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([]()
			{
				FGlobalTabmanager::Get()->TryInvokeTab(WcwSnapJumpTabName);
			}))
		);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FWcwSnapJumpEditorModule, WcwSnapJumpEditor)
