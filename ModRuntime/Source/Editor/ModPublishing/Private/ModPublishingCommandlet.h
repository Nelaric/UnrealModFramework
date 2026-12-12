// Copyright (c) 2026 Nelaric Contributors
/** @file ModPublishingCommandlet.h
 * @brief Noninteractive publication and game SDK operations from an Editor
 * host with ModPublishing enabled.
 */
#pragma once

#include "Commandlets/Commandlet.h"

#include "ModPublishingCommandlet.generated.h"

/** @brief Automation entry point. Each action must be explicitly named on
 * the command line.
 */
UCLASS(MinimalAPI)
class UModPublishingCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	/** @brief Initializes an Editor commandlet without a game client, server or
	 * interactive UI.
	 */
	UModPublishingCommandlet();

	/** @brief Run with -run=ModPublishing -Action=<action> -Request="<path>"
	 * -unattended -NullRHI.
	 * @param Params Publish and Retry take FModPublishDraft JSON. Inspect takes
	 * a .mod file. History takes a .uproject and -Guid=<guid>. PublishSDK,
	 * DownloadSDK, CheckSDK, LockSDK and UpdateSDK take FModSdkRequest JSON.
	 * Use -Output="<path>.json" for a machine-readable report.
	 * @validation Requires an explicit action and input. Delegates semantic
	 * validation to the Editor entry points.
	 * @retval 0 The complete action succeeded.
	 * @retval 1 The operation failed, timed out or was cancelled. A partial
	 * release may have receipts.
	 * @retval 2 Invalid command line, unreadable request or report write
	 * failure.
	 */
	virtual int32 Main(const FString& Params) override;
};
