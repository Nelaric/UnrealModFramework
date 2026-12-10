// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageEditor.h */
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
	void RegisterMenus();
	void StartPackaging();
	bool Tick(float DeltaTime);
	void Cancel();
	void CloseProcess();
	void Finish(const FText& Message, bool bSuccess);

	FProcHandle Process;
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	FTSTicker::FDelegateHandle TickHandle;
	TWeakPtr<SNotificationItem> Notification;
	FString PendingLog;
	FString WorkDirectory;
	FString OutputFile;
	double Deadline = 0;
	bool bStarting = false;
};
} // namespace Mod::Editor
