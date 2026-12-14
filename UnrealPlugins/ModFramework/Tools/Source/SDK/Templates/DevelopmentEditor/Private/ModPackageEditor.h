// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageEditor.h
 * @brief Provides Editor controls for packaging a development Mod.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"

class SNotificationItem;

namespace Mod::Editor
{
/// Owns the Mod toolbar.
class FModPackageEditor
{
public:
	/// Cancels work on shutdown.
	~FModPackageEditor();
	/// Registers the toolbar.
	void Startup();

private:
	/// Registers the menus in the mod package editor.
	void RegisterMenus();
	/// Starts the packaging for the mod package editor.
	void StartPackaging();
	/** @brief Returns the tick associated with the mod package editor.
	 * @param DeltaTime Delta time supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool Tick(float DeltaTime);
	/// Handles cancel for the mod package editor.
	void Cancel();
	/// Releases the process for the mod package editor.
	void CloseProcess();
	/** @brief Handles finish for the mod package editor.
	 * @param Message Text reported to the caller or diagnostic consumer.
	 * @param bSuccess Whether to apply the success behavior.
	 */
	void Finish(const FText& Message, bool bSuccess);

	/// Records the process selected for the mod package editor.
	FProcHandle Process;
	/// Address of the read pipe accessed through the mod package editor.
	void* ReadPipe = nullptr;
	/// Address of the write pipe accessed through the mod package editor.
	void* WritePipe = nullptr;
	/// Handle retained to remove the tick callback.
	FTSTicker::FDelegateHandle TickHandle;
	/// Records the notification selected for the mod package editor.
	TWeakPtr<SNotificationItem> Notification;
	/// Records the pending log selected for the mod package editor.
	FString PendingLog;
	/// Filesystem location for work used by the mod package editor.
	FString WorkDirectory;
	/// Filesystem location for output used by the mod package editor.
	FString OutputFile;
	/// Records the deadline selected for the mod package editor.
	double Deadline = 0;
	/// Flag consulted when handling starting in the mod package editor.
	bool bStarting = false;
};
} // namespace Mod::Editor
