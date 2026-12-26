// Copyright (c) 2026 WinterCrownWORKS. All Rights Reserved.
// Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class SDockTab;
class FSpawnTabArgs;
class FWcwSnapJumpEditorBridge;

/**
 * Editor module registering the "Wcw SnapJump Viewer" Nomad DockTab under Window
 * and managing the 127.0.0.1 Instant-ACK Loopback Editor Jump Bridge (v0.3.0+).
 */
class WCWSNAPJUMPEDITOR_API FWcwSnapJumpEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Convenience singleton accessor while WcwSnapJumpEditor module is loaded. */
	static FWcwSnapJumpEditorModule* GetPtr();

	/** Access the 127.0.0.1 loopback bridge (e.g. to check bound port or register a custom non-PIE Editor jump delegate). */
	FWcwSnapJumpEditorBridge* GetEditorBridge() const { return EditorBridge.Get(); }

private:
	TSharedRef<SDockTab> OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs);
	void RegisterMenus();

private:
	TUniquePtr<FWcwSnapJumpEditorBridge> EditorBridge;
};
