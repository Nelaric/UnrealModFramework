// Copyright (c) 2026 Nelaric Contributors
/** @file ModPublishingCommandlet.cpp
 * @brief Headless front end for the same Editor APIs used by native code
 * and Blueprints.
 */
#include "ModPublishingCommandlet.h"

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Parse.h"
#include "ModPublishing.h"
#include "ModSdkDistribution.h"
#include "PublishingFiles.h"

namespace Mod::Publishing
{
namespace
{
DEFINE_LOG_CATEGORY_STATIC(LogModPublishing, Log, All);

int32 InputError(const FString& Error)
{
	UE_LOG(LogModPublishing, Error, TEXT("%s"), *Error);
	return 2;
}

template <typename T> int32 OutputReport(const T& Report, const FString& Output)
{
	FString Json;
	if (!FJsonObjectConverter::UStructToJsonObjectString(Report, Json, 0, CPF_Deprecated))
	{
		return InputError(TEXT("Cannot serialize the publication report."));
	}
	if (Output.IsEmpty())
	{
		UE_LOG(LogModPublishing, Display, TEXT("%s"), *Json);
	}
	else
	{
		FString Error;
		if (!Files::WriteText(Output, Json, Error))
		{
			return InputError(Error);
		}
		UE_LOG(LogModPublishing, Display, TEXT("Wrote %s"), *Output);
	}
	if (!Report.bSuccess)
	{
		UE_LOG(LogModPublishing, Error, TEXT("%s"), *Report.Error);
		return 1;
	}
	return 0;
}

FModPublishReport PublishAndWait(const FModPublishDraft& Draft, EModPublishMode Mode)
{
	TOptional<FModPublishReport> Result;
	auto Cancel = Publish(Draft, Mode, [&Result](FModPublishReport Report) { Result.Emplace(MoveTemp(Report)); });
	double Previous = FPlatformTime::Seconds();
	const double Deadline = Previous + 2.0 * 60.0 * 60.0;
	while (!Result.IsSet())
	{
		const double Now = FPlatformTime::Seconds();
		if (IsEngineExitRequested() || Now >= Deadline)
		{
			// Batch cancellation delivers a terminal report synchronously, even for a non-cancellable adapter.
			Cancel();
			break;
		}
		// Commandlets have no normal frame loop. Provider HTTP, platform and game-thread completions need both.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(static_cast<float>(Now - Previous));
		Previous = Now;
		FPlatformProcess::Sleep(0.01f);
	}
	return MoveTemp(Result.GetValue());
}

int32 RunPublication(const FString& Request, EModPublishMode Mode, const FString& Output)
{
	FModPublishDraft Draft;
	FString Error;
	if (!UModPublishingLibrary::LoadPublishDraft(Request, Draft, Error))
	{
		return InputError(Error);
	}
	return OutputReport(PublishAndWait(Draft, Mode), Output);
}

int32 RunSdk(const FString& Request, const FString& Action, const FString& Output)
{
	static const TMap<FString, EModSdkAction> Actions = {{TEXT("PublishSDK"), EModSdkAction::Publish},
	                                                     {TEXT("DownloadSDK"), EModSdkAction::Download},
	                                                     {TEXT("CheckSDK"), EModSdkAction::Check},
	                                                     {TEXT("UpdateSDK"), EModSdkAction::Update},
	                                                     {TEXT("LockSDK"), EModSdkAction::Lock}};
	const EModSdkAction* Operation = Actions.Find(Action);
	if (!Operation)
	{
		return InputError(TEXT("Unknown ModPublishing action: ") + Action);
	}
	FModSdkRequest Job;
	FString Error;
	if (!Files::Read(Request, Job, Error))
	{
		return InputError(Error);
	}
	return OutputReport(UModSdkDistributionLibrary::DistributeGameSDK(*Operation, Job), Output);
}

int32 RunInspection(const FString& Request, const FString& Output)
{
	FModListing Listing;
	FModProviderResult Result;
	Result.bSuccess = UModPublishingLibrary::ReadModListing(Request, Listing, Result.Error);
	if (Result.bSuccess)
	{
		Result.Items.Add(MoveTemp(Listing));
		Result.Total = 1;
	}
	return OutputReport(Result, Output);
}
} // namespace
} // namespace Mod::Publishing

UModPublishingCommandlet::UModPublishingCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UModPublishingCommandlet::Main(const FString& Params)
{
	using namespace Mod::Publishing;
	FString Action, Request, Output;
	if (!FParse::Value(*Params, TEXT("-Action="), Action) || !FParse::Value(*Params, TEXT("-Request="), Request) ||
	    Action.IsEmpty() || Request.IsEmpty())
	{
		return InputError(TEXT("Expected -Action=<action> -Request=\"<input file>\"."));
	}
	Request = Files::EditorPath(Request);
	if (FParse::Value(*Params, TEXT("-Output="), Output))
	{
		Output = Files::EditorPath(Output);
		if (!FPaths::GetExtension(Output).Equals(TEXT("json"), ESearchCase::IgnoreCase) ||
		    FPaths::IsSamePath(Output, Request))
		{
			return InputError(TEXT("Select a separate JSON output file."));
		}
	}
	if (Action == TEXT("Inspect"))
	{
		return RunInspection(Request, Output);
	}
	if (Action == TEXT("History"))
	{
		FString Id;
		FGuid Guid;
		if (!FParse::Value(*Params, TEXT("-Guid="), Id) || !FGuid::Parse(Id, Guid) || !Guid.IsValid())
		{
			return InputError(TEXT("History requires -Guid=<Mod GUID>."));
		}
		return OutputReport(UModPublishingLibrary::GetPublishHistory(Request, Guid), Output);
	}
	if (Action == TEXT("Publish") || Action == TEXT("Retry"))
	{
		const auto Mode = Action == TEXT("Publish") ? EModPublishMode::Publish : EModPublishMode::RetryFailed;
		return RunPublication(Request, Mode, Output);
	}
	return RunSdk(Request, Action, Output);
}
