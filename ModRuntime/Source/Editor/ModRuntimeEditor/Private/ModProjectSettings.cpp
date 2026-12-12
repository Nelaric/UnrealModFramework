// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectSettings.cpp
 * @brief Edits project defaults without flattening platform overrides or unrelated INI entries.
 */
#include "ModProjectSettings.h"

#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ModExportMetadataOptions.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "ModProjectSettings"

namespace Mod::RuntimeEditor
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
		ShowSettingsError(LOCTEXT("ReadFailed", "无法读取 Config/DefaultGameMod.ini，未保存 Mod 设置。"));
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
		ShowSettingsError(LOCTEXT("WriteFailed", "无法保存 Config/DefaultGameMod.ini，请确认文件可写。"));
		return false;
	}
	return true;
}

bool IsSDKName(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return true;
	}
	if (Name.Len() > 80 || !FChar::IsAlpha(Name[0]))
	{
		return false;
	}
	for (const TCHAR C : Name)
	{
		if (C > 127 || (!FChar::IsAlnum(C) && C != '_'))
		{
			return false;
		}
	}
	return true;
}

bool IsSDKVersion(const FString& Version)
{
	if (Version.IsEmpty())
	{
		return true;
	}
	int32 Dots = 0;
	bool bHasDigit = false;
	for (const TCHAR C : Version)
	{
		if (C >= '0' && C <= '9')
		{
			bHasDigit = true;
		}
		else if (C == '.' && bHasDigit)
		{
			++Dots;
			bHasDigit = false;
		}
		else
		{
			return false;
		}
	}
	return bHasDigit && Dots == 2;
}

bool ValidateSettings(const UModProjectSettings& Settings)
{
	if (!IsSDKName(Settings.PluginName) || !IsSDKName(Settings.NativeNamespace) ||
	    Settings.PluginName.Equals(TEXT("ModDevelopmentSDKEditor"), ESearchCase::IgnoreCase))
	{
		ShowSettingsError(LOCTEXT("InvalidName", "SDK 插件名和命名空间须以英文字母开头，仅含字母、数字和下划线，最多 "
		                                         "80 个字符。插件名不能使用 ModDevelopmentSDKEditor。"));
		return false;
	}
	if (!IsSDKVersion(Settings.SDKVersion))
	{
		ShowSettingsError(LOCTEXT("InvalidVersion", "SDK 版本请填写三段数字，例如 1.0.0，或留空使用默认值。"));
		return false;
	}
	TSet<FName> Names;
	for (const FString& Name : Settings.EnabledProviders)
	{
		// A new array row starts empty until the user types its name.
		if (Name.IsEmpty())
		{
			continue;
		}
		if (Name.Len() >= NAME_SIZE || Name != Name.TrimStartAndEnd() || Name.Contains(TEXT("[")) ||
		    Name.Contains(TEXT("]")) || Name.Contains(TEXT("\n")) || Name.Contains(TEXT("\r")))
		{
			ShowSettingsError(LOCTEXT("InvalidProvider", "分发平台名称过长或含首尾空格、方括号、换行符。"));
			return false;
		}
		const FName Id(*Name);
		if (Id.IsNone() || Names.Contains(Id))
		{
			ShowSettingsError(LOCTEXT("DuplicateProvider", "分发平台名称须唯一，且不能为 None。"));
			return false;
		}
		Names.Add(Id);
	}
	return true;
}

// Each editable field maps to its existing INI key. The two optional booleans use a three-state editor.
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
		else if (Key == TEXT("LoginMode"))
		{
			FString Mode;
			if (Config.GetString(*Section, *Key, Mode))
			{
				const int64 Index = StaticEnum<EModProviderLoginMode>()->GetValueByNameString(Mode);
				if (Index != INDEX_NONE)
				{
					*static_cast<EModProviderLoginMode*>(Value) = static_cast<EModProviderLoginMode>(Index);
				}
			}
		}
		else if (Property.IsA<FEnumProperty>())
		{
			bool bEnabled = false;
			if (Config.GetBool(*Section, *Key, bEnabled))
			{
				*static_cast<EModSettingOverride*>(Value) =
				    bEnabled ? EModSettingOverride::Enabled : EModSettingOverride::Disabled;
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
		else if (Key == TEXT("LoginMode"))
		{
			const auto Mode = *static_cast<const EModProviderLoginMode*>(Value);
			Entry.SetString(*Section, *Key,
			                *StaticEnum<EModProviderLoginMode>()->GetNameStringByValue(static_cast<int64>(Mode)));
		}
		else if (Property.IsA<FEnumProperty>())
		{
			const auto Override = *static_cast<const EModSettingOverride*>(Value);
			if (Override == EModSettingOverride::Automatic)
			{
				return {};
			}
			Entry.SetBool(*Section, *Key, Override == EModSettingOverride::Enabled);
		}

		// Use UE's quoting and escaping, but replace only this key in the original project file.
		FString Text;
		Entry.WriteToString(Text);
		Text.RemoveFromStart(TEXT("[") + Section + TEXT("]"));
		return Text.TrimStartAndEnd();
	}
};

void VisitProject(UModProjectSettings& Settings, TFunctionRef<void(const FSetting&)> Visit)
{
	for (TFieldIterator<FProperty> It(UModProjectSettings::StaticClass()); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit) ||
		    It->GetFName() == GET_MEMBER_NAME_CHECKED(UModProjectSettings, Providers))
		{
			continue;
		}
		const FString& Section = It->GetMetaData(TEXT("Category"));
		const FString Key = It->IsA<FEnumProperty>() ? TEXT("b") + It->GetName() : It->GetName();
		Visit({Section, Key, **It, It->ContainerPtrToValuePtr<void>(&Settings)});
	}
}

void VisitProviders(UModProjectSettings& Settings, TFunctionRef<void(const FSetting&)> Visit)
{
	for (FModProjectProvider& Provider : Settings.Providers)
	{
		const FString Section = TEXT("ModDistribution.Provider.") + Provider.InstanceName;
		for (TFieldIterator<FProperty> It(FModProjectProvider::StaticStruct()); It; ++It)
		{
			if (It->GetFName() != GET_MEMBER_NAME_CHECKED(FModProjectProvider, InstanceName))
			{
				Visit({Section, It->GetName(), **It, It->ContainerPtrToValuePtr<void>(&Provider)});
			}
		}
	}
}

void LoadProviders(UModProjectSettings& Settings, const FConfigFile& Config)
{
	Settings.Providers.Reset();
	TSet<FName> Seen;
	for (const FString& Name : Settings.EnabledProviders)
	{
		const FString Instance = Name.TrimStartAndEnd();
		if (Instance.Len() >= NAME_SIZE)
		{
			continue;
		}
		const FName Id(*Instance);
		if (!Id.IsNone() && !Seen.Contains(Id))
		{
			Seen.Add(Id);
			Settings.Providers.AddDefaulted_GetRef().InstanceName = Instance;
		}
	}
	VisitProviders(Settings, [&Config](const FSetting& Setting) { Setting.Load(Config); });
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
} // namespace Mod::RuntimeEditor

void UModProjectSettings::LoadSettings()
{
	using namespace Mod::RuntimeEditor;
	using namespace Mod::ExportMetadata;
	FString Source;
	if (!ReadProjectFile(Source))
	{
		SavedValues.Reset();
		return;
	}

	FConfigFile Config;
	Config.CombineFromBuffer(Source, ProjectConfigPath());
	// The export reader distinguishes absent options from deliberately cleared lists.
	APIScopes = FOptions::Load(EOptionKind::APIScope);
	APIThreads = FOptions::Load(EOptionKind::APIThread);
	APIPermissions = FOptions::Load(EOptionKind::APIPermission);
	EventSourceScopes = FOptions::Load(EOptionKind::EventSourceScope);
	EventPublishRules = FOptions::Load(EOptionKind::EventPublishRule);
	SavedValues.Reset();
	VisitProject(*this,
	             [&](const FSetting& Setting)
	             {
		             if (Setting.Section != TEXT("ModExportMetadata"))
		             {
			             Setting.Property.CopyCompleteValue(
			                 Setting.Value,
			                 Setting.Property.ContainerPtrToValuePtr<void>(GetDefault<UModProjectSettings>()));
			             Setting.Load(Config);
		             }
		             SavedValues.Add(Setting.Id(), Setting.Snapshot());
	             });
	LoadProviders(*this, Config);
	VisitProviders(*this, [this](const FSetting& Setting) { SavedValues.Add(Setting.Id(), Setting.Snapshot()); });
}

bool UModProjectSettings::SaveSettings()
{
	using namespace Mod::RuntimeEditor;
	if (SavedValues.IsEmpty() || !ValidateSettings(*this))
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
	bool bReloadProviders = false;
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
			bReloadProviders |= Setting.Key == TEXT("EnabledProviders");
		}
	};
	VisitProject(*this, Collect);
	VisitProviders(*this, Collect);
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
	if (bReloadProviders)
	{
		FConfigFile Config;
		Config.CombineFromBuffer(Updated, ProjectConfigPath());
		LoadProviders(*this, Config);
		VisitProviders(*this, [this](const FSetting& Setting) { SavedValues.Add(Setting.Id(), Setting.Snapshot()); });
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
