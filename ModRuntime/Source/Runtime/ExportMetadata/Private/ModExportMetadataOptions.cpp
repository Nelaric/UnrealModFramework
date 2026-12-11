// Copyright (c) 2026 Nelaric Contributors
#include "ModExportMetadataOptions.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "ModExportMetadataSchema.h"

namespace Mod::ExportMetadata
{
namespace
{
constexpr TCHAR SectionName[] = TEXT("ModExportMetadata");

const TCHAR* GetConfigKey(const EOptionKind Kind)
{
	switch (Kind)
	{
	case EOptionKind::APIScope:
		return TEXT("APIScopes");
	case EOptionKind::APIThread:
		return TEXT("APIThreads");
	case EOptionKind::APIPermission:
		return TEXT("APIPermissions");
	case EOptionKind::EventSourceScope:
		return TEXT("EventSourceScopes");
	case EOptionKind::EventPublishRule:
		return TEXT("EventPublishRules");
	}
	return nullptr;
}

TArray<FString> GetDefaultChoices(const EOptionKind Kind)
{
	using namespace Schema;
	switch (Kind)
	{
	case EOptionKind::APIScope:
		return {ANSI_TO_TCHAR(WorldScope), ANSI_TO_TCHAR(PlayerScope)};
	case EOptionKind::APIThread:
		return {ANSI_TO_TCHAR(DefaultAPIThread)};
	case EOptionKind::EventSourceScope:
		return {ANSI_TO_TCHAR(WorldScope)};
	case EOptionKind::EventPublishRule:
		return {ANSI_TO_TCHAR(DefaultEventPublishRule), ANSI_TO_TCHAR(NextTickEventPublishRule)};
	case EOptionKind::APIPermission:
		return {};
	}
	return {};
}

bool HasExplicitOption(const TArray<FString>& Layers, const TCHAR* Key)
{
	// RATIONALE: An array removal can erase the merged key. Inspect the
	// loaded layers so an intentionally cleared choice set stays empty.
	for (const FString& Path : Layers)
	{
		FConfigFile Layer;
		Layer.Read(Path);
		const FConfigSection* Options = Layer.FindSection(SectionName);
		if (!Options)
		{
			continue;
		}
		for (const auto& Option : *Options)
		{
			FString BaseKey = Option.Key.ToString();
			constexpr TCHAR ArrayModifiers[] = TEXT("+-.!@*^");
			if (!BaseKey.IsEmpty() && FCString::Strchr(ArrayModifiers, BaseKey[0]))
			{
				BaseKey.RightChopInline(1, EAllowShrinking::No);
				BaseKey.TrimStartInline();
			}
			if (BaseKey.Equals(Key, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
	}
	return false;
}
} // namespace

TArray<FString> FOptions::Load(const EOptionKind Kind)
{
	TArray<FString> Choices;
	const TCHAR* Key = GetConfigKey(Kind);
	if (!Key)
	{
		return Choices;
	}
	FConfigFile GameMod;
	FConfigModificationTracker Tracker;
	Tracker.bTrackLoadedFiles = true;
	FConfigContext Context = FConfigContext::ReadIntoLocalFile(GameMod);
	Context.ChangeTracker = &Tracker;
	Context.Load(TEXT("GameMod"));

	TArray<FString> RawChoices;
	GameMod.GetArray(SectionName, Key, RawChoices);
	if (RawChoices.IsEmpty() && !HasExplicitOption(Tracker.LoadedFiles, Key))
	{
		return GetDefaultChoices(Kind);
	}
	for (FString& Choice : RawChoices)
	{
		Choice.TrimStartAndEndInline();
		if (!Choice.IsEmpty() && !Choice.Contains(TEXT(",")) && !Choices.Contains(Choice))
		{
			Choices.Add(MoveTemp(Choice));
		}
	}
	return Choices;
}

bool FOptions::Contains(const EOptionKind Kind, const FString& Value)
{
	return !Value.IsEmpty() && Load(Kind).Contains(Value);
}
} // namespace Mod::ExportMetadata
