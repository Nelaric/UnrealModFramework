// Copyright (c) 2026 Nelaric Contributors
#include "ModAuthoring.h"

#include "HAL/FileManager.h"
#include "ModPackageImplementations.h"
#include "ModAuthoringRegistry.inl"

namespace Mod::Editor
{
void FModAuthoring::Register(const TCHAR* Id, const TCHAR* Resources, TUniquePtr<IModAuthoring> Tool)
{
	FModAuthoringJob Job{
	    Base.SDK, Base.Work, Base.Deadline, Base.Settings, Base.Services, Base.Inventory, Id, Base.SDK / Resources, {}};
	Providers.Add(FProvider{MoveTemp(Job), MoveTemp(Tool)});
}

bool FModAuthoring::Preview(const FString& SDK, TFunctionRef<bool(const FString&, IModAuthoring&)> Visit)
{
	const FString Work;
	FJsonObject Settings;
	FAuthorServices Services;
	TArray<TSharedPtr<FJsonValue>> Inventory;
	FModAuthoring Adapters({SDK, Work, 0, Settings, Services, Inventory, {}, {}, {}});
	for (const auto& Provider : Adapters.Providers)
	{
		if (!Visit(Provider.Job.ExecutorId, *Provider.Tool))
		{
			return false;
		}
	}
	return true;
}

bool FModAuthoring::GenerateSDK(FString& Error)
{
	Env::FGameCatalog Game;
	if (!ReadAuthorCatalog(Game, Error))
	{
		return false;
	}
	for (auto& Provider : Providers)
	{
		const FString Output = Provider.Job.Resources / TEXT("Generated");
		if (!IFileManager::Get().MakeDirectory(*Output, true) || !Provider.Tool->GenerateSDK(Game, Output, Error))
		{
			Error = Provider.Job.ExecutorId + TEXT(": could not generate SDK resources. ") + Error;
			return false;
		}
	}
	return true;
}

bool FModAuthoring::Collect(bool& bHasPrograms, FString& Error)
{
	bHasPrograms = false;
	for (auto& Provider : Providers)
	{
		if (!Provider.Tool->Collect(Provider.Job, Error))
		{
			return false;
		}
		bHasPrograms |= !Provider.Job.Classes.IsEmpty();
	}
	return true;
}

bool FModAuthoring::CollectAssetReferences(FAssetReferences& Out, FString& Error)
{
	for (auto& Provider : Providers)
	{
		if (!Provider.Tool->CollectAssetReferences(Base.SDK, Out, Error))
		{
			return false;
		}
	}
	return true;
}

bool FModAuthoring::Bind(const TMap<FName, FString>& Migrated, TArray<TSharedPtr<FJsonValue>>& Classes,
                         TSharedPtr<FJsonObject>& Extensions, FString& Error)
{
	for (auto& Provider : Providers)
	{
		auto& Job = Provider.Job;
		if (!Provider.Tool->CollectAssets(Job, Migrated, Error))
		{
			return false;
		}
		for (const auto& Entry : Job.Classes)
		{
			const TSharedPtr<FJsonObject>* Item = nullptr;
			FString Id;
			if (!Entry || !Entry->TryGetObject(Item) || !*Item ||
			    ((*Item)->HasField(TEXT("executorId")) && (!(*Item)->TryGetStringField(TEXT("executorId"), Id) ||
			                                               !Id.Equals(Job.ExecutorId, ESearchCase::CaseSensitive))))
			{
				Error = TEXT("Invalid implementation for executor ") + Job.ExecutorId;
				return false;
			}
			(*Item)->SetStringField(TEXT("executorId"), Job.ExecutorId);
		}
		if (!MergeModContracts(*Job.Requirements, Job.Classes, Extensions) ||
		    Classes.Num() + Job.Classes.Num() > PackageWire::MaxImplementations)
		{
			Error = TEXT("Invalid or conflicting SDK requirements for ") + Job.ExecutorId;
			return false;
		}
		Classes.Append(Job.Classes);
	}
	return true;
}

bool FModAuthoring::Compile(TArray<FProgramOutput>& Files, FString& Error)
{
	for (auto& Provider : Providers)
	{
		TArray<FProgramOutput> Output;
		if (!Provider.Tool->Compile(Provider.Job, Output, Error))
		{
			return false;
		}
		for (auto& File : Output)
		{
			File.ExecutorId = Provider.Job.ExecutorId;
			Files.Add(MoveTemp(File));
		}
	}
	return true;
}
} // namespace Mod::Editor
