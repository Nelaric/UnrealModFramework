// Copyright (c) 2026 Nelaric Contributors
/** @file ModSettingsPage.cpp
 * @brief Edits Mod defaults while preserving unrelated project settings.
 */
#include "ModSettingsPage.h"

#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModSettingsPage"

namespace Mod::FrameworkEditor
{
namespace
{
FString ProjectConfigPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultGameMod.ini"));
}

void ShowSettingsError(const FText& Message)
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 8.0f;
	if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

bool ReadProjectFile(FString& Text)
{
	const FString Path = ProjectConfigPath();
	if (FPaths::FileExists(Path) && !FFileHelper::LoadFileToString(Text, *Path))
	{
		ShowSettingsError(
		    LOCTEXT("ReadFailed", "Could not read Config/DefaultGameMod.ini. Mod settings were not saved."));
		return false;
	}
	return true;
}

bool WriteProjectFile(const FString& Text)
{
	const FString Path = ProjectConfigPath();
	const FString Temporary = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	auto& Files = IFileManager::Get();
	if (!Files.MakeDirectory(*FPaths::GetPath(Path), true) ||
	    !FFileHelper::SaveStringToFile(Text, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
	    !Files.Move(*Path, *Temporary, true, false))
	{
		Files.Delete(*Temporary);
		ShowSettingsError(
		    LOCTEXT("WriteFailed", "Could not save Config/DefaultGameMod.ini. Make sure the file is writable."));
		return false;
	}
	return true;
}

// A section and key refer to one editable field for the duration of a load or save.
struct FSetting
{
	FString Section;
	FString Key;
	const FProperty& Property;
	void* Value;

	FString Id() const
	{
		return Section + TEXT("/") + Key;
	}

	FString Snapshot() const
	{
		FString Result;
		Property.ExportTextItem_Direct(Result, Value, nullptr, nullptr, PPF_Delimited);
		return Result;
	}

	bool IsOverride() const
	{
		const auto* Enum = CastField<FEnumProperty>(&Property);
		return Enum && Enum->GetEnum() == StaticEnum<EModSettingOverride>();
	}

	void Load(const FConfigFile& Config) const
	{
		if (Property.IsA<FArrayProperty>())
		{
			Config.GetArray(*Section, *Key, *static_cast<TArray<FString>*>(Value));
		}
		else if (Property.IsA<FStrProperty>())
		{
			Config.GetString(*Section, *Key, *static_cast<FString*>(Value));
		}
		else if (Property.IsA<FBoolProperty>())
		{
			Config.GetBool(*Section, *Key, *static_cast<bool*>(Value));
		}
		else if (Property.IsA<FFloatProperty>())
		{
			Config.GetFloat(*Section, *Key, *static_cast<float*>(Value));
		}
		else if (IsOverride())
		{
			bool bEnabled = false;
			if (Config.GetBool(*Section, *Key, bEnabled))
			{
				*static_cast<EModSettingOverride*>(Value) =
				    bEnabled ? EModSettingOverride::Enabled : EModSettingOverride::Disabled;
			}
		}
		else if (const auto* Enum = CastField<FEnumProperty>(&Property))
		{
			FString Name;
			if (Config.GetString(*Section, *Key, Name))
			{
				const int64 Index = Enum->GetEnum()->GetValueByNameString(Name);
				if (Index != INDEX_NONE)
				{
					Enum->GetUnderlyingProperty()->SetIntPropertyValue(Value, Index);
				}
			}
		}
	}

	FString Serialize() const
	{
		FConfigFile Entry;
		if (Property.IsA<FArrayProperty>())
		{
			// An empty array explicitly clears an inherited list, including built-in export choices.
			Entry.SetString(*Section, *(TEXT("!") + Key), TEXT("ClearArray"));
			Entry.SetArray(*Section, *(TEXT("+") + Key), *static_cast<const TArray<FString>*>(Value));
		}
		else if (Property.IsA<FStrProperty>())
		{
			const FString& Text = *static_cast<const FString*>(Value);
			if (Text.IsEmpty())
			{
				return {};
			}
			Entry.SetString(*Section, *Key, *Text);
		}
		else if (Property.IsA<FBoolProperty>())
		{
			Entry.SetBool(*Section, *Key, *static_cast<const bool*>(Value));
		}
		else if (Property.IsA<FFloatProperty>())
		{
			Entry.SetFloat(*Section, *Key, *static_cast<const float*>(Value));
		}
		else if (IsOverride())
		{
			const auto Override = *static_cast<const EModSettingOverride*>(Value);
			if (Override == EModSettingOverride::Automatic)
			{
				return {};
			}
			Entry.SetBool(*Section, *Key, Override == EModSettingOverride::Enabled);
		}
		else if (const auto* Enum = CastField<FEnumProperty>(&Property))
		{
			const int64 Index = Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value);
			Entry.SetString(*Section, *Key, *Enum->GetEnum()->GetNameStringByValue(Index));
		}

		// Use UE's quoting and escaping, but replace only this key in the original project file.
		FString Text;
		Entry.WriteToString(Text);
		Text.RemoveFromStart(TEXT("[") + Section + TEXT("]"));
		return Text.TrimStartAndEnd();
	}
};

void VisitFields(const FString& Section, const UStruct& Type, void* Data, TFunctionRef<void(const FSetting&)> Visit)
{
	const FString& DefaultSection = Section.IsEmpty() ? Type.GetMetaData(TEXT("ModConfigSection")) : Section;
	for (TFieldIterator<FProperty> It(&Type); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit) || It->HasAnyPropertyFlags(CPF_EditConst))
		{
			continue;
		}
		// Nested records are edited in their own sections.
		const auto* Array = CastField<FArrayProperty>(*It);
		if (Array && !Array->Inner->IsA<FStrProperty>())
		{
			continue;
		}
		const FString* Override = It->FindMetaData(TEXT("ModConfigSection"));
		FSetting Field{Override ? *Override : DefaultSection, It->GetName(), **It,
		               It->ContainerPtrToValuePtr<void>(Data)};
		if (Field.IsOverride())
		{
			Field.Key = TEXT("b") + Field.Key;
		}
		Visit(Field);
	}
}

bool MatchesKey(const FString& Line, const FString& Key)
{
	FString Name;
	Line.Split(TEXT("="), &Name, nullptr);
	if (Name.IsEmpty() && Line.StartsWith(TEXT("!")))
	{
		Name = Line;
	}
	if (!Name.IsEmpty() && FCString::Strchr(TEXT("+-.!"), Name[0]))
	{
		Name.RightChopInline(1, EAllowShrinking::No);
	}
	return Name.TrimStartAndEnd().Equals(Key, ESearchCase::IgnoreCase);
}

// Keep other keys, comments and array operators intact. UE's single-property updater only handles scalars.
void UpdateLines(TArray<FString>& Lines, const FSetting& Setting, const FString& Replacement)
{
	const FString Header = TEXT("[") + Setting.Section + TEXT("]");
	int32 InsertAt = INDEX_NONE;
	bool bInSection = false;
	for (int32 Index = 0; Index < Lines.Num();)
	{
		const FString Line = Lines[Index].TrimStartAndEnd();
		if (Line.StartsWith(TEXT("[")) && Line.EndsWith(TEXT("]")))
		{
			bInSection = Line.Equals(Header, ESearchCase::IgnoreCase);
			if (bInSection)
			{
				InsertAt = Index + 1;
			}
		}
		else if (bInSection && MatchesKey(Line, Setting.Key))
		{
			InsertAt = Index;
			Lines.RemoveAt(Index, 1, EAllowShrinking::No);
			continue;
		}
		++Index;
	}

	if (Replacement.IsEmpty())
	{
		return;
	}
	if (InsertAt == INDEX_NONE)
	{
		if (!Lines.IsEmpty() && !Lines.Last().IsEmpty())
		{
			Lines.AddDefaulted();
		}
		Lines.Add(Header);
		InsertAt = Lines.Num();
	}
	TArray<FString> Values;
	Replacement.ParseIntoArrayLines(Values);
	Lines.Insert(Values, InsertAt);
}
} // namespace
} // namespace Mod::FrameworkEditor

void UModSettingsPage::LoadSettings()
{
	using namespace Mod::FrameworkEditor;
	SavedValues.Reset();
	FString Source;
	if (!ReadProjectFile(Source))
	{
		return;
	}

	FConfigFile Config;
	Config.CombineFromBuffer(Source, ProjectConfigPath());
	const UObject* Defaults = GetClass()->GetDefaultObject();
	VisitFields({}, *GetClass(), this,
	            [&](const FSetting& Field)
	            {
		            Field.Property.CopyCompleteValue(Field.Value,
		                                             Field.Property.ContainerPtrToValuePtr<void>(Defaults));
		            Field.Load(Config);
	            });
	OnSettingsLoaded();
	const auto Remember = [this](const FSetting& Field) { SavedValues.Add(Field.Id(), Field.Snapshot()); };
	VisitFields({}, *GetClass(), this, Remember);
	VisitSections(
	    [&](const FString& Section, const UStruct& Type, void* Data)
	    {
		    VisitFields(Section, Type, Data,
		                [&](const FSetting& Field)
		                {
			                Field.Load(Config);
			                Remember(Field);
		                });
	    });
}

bool UModSettingsPage::SaveSettings()
{
	using namespace Mod::FrameworkEditor;
	const FText Error = ValidateSettings();
	if (!Error.IsEmpty())
	{
		ShowSettingsError(Error);
	}
	if (SavedValues.IsEmpty() || !Error.IsEmpty())
	{
		LoadSettings();
		return false;
	}
	FString Source;
	if (!ReadProjectFile(Source))
	{
		SavedValues.Reset();
		return false;
	}

	TArray<FString> Lines;
	Source.ParseIntoArrayLines(Lines, false);
	bool bRebuildSections = false;
	TMap<FString, FString> Changes;
	const auto Collect = [&](const FSetting& Setting)
	{
		const FString Id = Setting.Id();
		const FString Value = Setting.Snapshot();
		const FString* Previous = SavedValues.Find(Id);
		if (Previous && !Previous->Equals(Value, ESearchCase::CaseSensitive))
		{
			UpdateLines(Lines, Setting, Setting.Serialize());
			Changes.Add(Id, Value);
			bRebuildSections |= Setting.Property.HasMetaData(TEXT("RebuildSections"));
		}
	};
	VisitFields({}, *GetClass(), this, Collect);
	VisitSections([&](const FString& Section, const UStruct& Type, void* Data)
	              { VisitFields(Section, Type, Data, Collect); });
	if (Changes.IsEmpty())
	{
		return true;
	}

	const TCHAR* Newline = Source.Contains(TEXT("\r\n")) ? TEXT("\r\n") : TEXT("\n");
	FString Updated = FString::Join(Lines, Newline);
	if (!Updated.EndsWith(Newline))
	{
		Updated += Newline;
	}
	if (!WriteProjectFile(Updated))
	{
		LoadSettings();
		return false;
	}

	SavedValues.Append(MoveTemp(Changes));
	FConfigContext::ForceReloadIntoGConfig().Load(TEXT("GameMod"));
	if (bRebuildSections)
	{
		LoadSettings();
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
