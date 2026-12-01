// Copyright (c) 2026 Nelaric Contributors
#include "MetadataOptionsExporter.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "ModExportMetadataOptions.h"
#include "ModExportMetadataSchema.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/CoreRedirects.h"

namespace
{
namespace Schema = Mod::ExportMetadata::Schema;
using Mod::ExportMetadata::EOptionKind;

struct FOptionBinding
{
	const TCHAR* Key;
	EOptionKind Kind;
};

FString AbsolutePath(const FString& Path)
{
	FString Result = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeFilename(Result);
	FPaths::CollapseRelativeDirectories(Result);
	return Result;
}

TArray<TSharedPtr<FJsonValue>> JsonStrings(const TArray<FString>& Strings)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& String : Strings)
	{
		Values.Add(MakeShared<FJsonValueString>(String));
	}
	return Values;
}

bool AddFunctionRedirects(FConfigContext&& Context, FConfigFile& Config, const FString& IniName,
                          TMap<FString, FString>& Redirects)
{
	// UE consumes [CoreRedirects] during startup. Reload the merged configuration into a local file.
	Context.bForceReload = true;
	Context.bWriteDestIni = false;
	FString IniFile;
	if (!Context.Load(*IniName, IniFile))
	{
		return false;
	}
	TArray<FString> Entries;
	Config.GetArray(TEXT("CoreRedirects"), TEXT("FunctionRedirects"), Entries);
	for (const FString& Entry : Entries)
	{
		Redirects.FindOrAdd(Entry) = AbsolutePath(IniFile);
	}
	return true;
}

void LocateFunctionRedirects(const TArray<FString>& ConfigFiles, TMap<FString, FString>& Redirects)
{
	for (const FString& File : ConfigFiles)
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *File))
		{
			continue;
		}
		bool bCoreRedirects = false;
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FString Line = Lines[Index].TrimStartAndEnd();
			if (Line.StartsWith(TEXT("[")))
			{
				bCoreRedirects = Line.Equals(TEXT("[CoreRedirects]"), ESearchCase::IgnoreCase);
			}
			FString Key;
			FString Value;
			if (bCoreRedirects && Line.Split(TEXT("="), &Key, &Value))
			{
				Key.TrimEndInline();
				Key.RemoveFromStart(TEXT("+"));
				Key.RemoveFromStart(TEXT("."));
				if (Key.Equals(TEXT("FunctionRedirects"), ESearchCase::IgnoreCase))
				{
					if (FString* Location = Redirects.Find(Value.TrimStartAndEnd()))
					{
						*Location = FString::Printf(TEXT("%s(%d,1)"), *AbsolutePath(File), Index + 1);
					}
				}
			}
		}
	}
}

TSharedRef<FJsonObject> JsonRedirectName(const FCoreRedirectObjectName& Name)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("Package"), Name.PackageName.IsNone() ? FString() : Name.PackageName.ToString());
	Json->SetStringField(TEXT("Class"), Name.OuterName.IsNone() ? FString() : Name.OuterName.ToString());
	Json->SetStringField(TEXT("Function"), Name.ObjectName.IsNone() ? FString() : Name.ObjectName.ToString());
	return Json;
}

TArray<TSharedPtr<FJsonValue>> JsonFunctionRedirects(const TMap<FString, FString>& Redirects)
{
	TArray<FString> Entries;
	Redirects.GetKeys(Entries);
	Entries.Sort();
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& Entry : Entries)
	{
		bool bRemoved = false;
		FParse::Bool(*Entry, TEXT("Removed="), bRemoved);
		if (bRemoved)
		{
			continue;
		}
		bool bSubstring = false;
		bool bWildcard = false;
		FString OldName;
		FString NewName;
		FParse::Bool(*Entry, TEXT("MatchSubstring="), bSubstring);
		FParse::Bool(*Entry, TEXT("MatchWildcard="), bWildcard);
		FParse::Value(*Entry, TEXT("OldName="), OldName);
		const bool bHasNewName = FParse::Value(*Entry, TEXT("NewName="), NewName) && !NewName.IsEmpty();
		const FCoreRedirect Redirect(ECoreRedirectFlags::Type_Function, OldName, NewName);
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetObjectField(TEXT("OldName"), JsonRedirectName(Redirect.OldName));
		Json->SetObjectField(TEXT("NewName"), JsonRedirectName(Redirect.NewName));
		Json->SetStringField(TEXT("Location"), Redirects.FindChecked(Entry));
		Json->SetStringField(TEXT("Entry"), Entry);
		Json->SetBoolField(TEXT("Pattern"), bSubstring || bWildcard);
		Json->SetBoolField(TEXT("HasNewName"), bHasNewName);
		Values.Add(MakeShared<FJsonValueObject>(Json));
	}
	return Values;
}
TArray<FString> GetConfigRoots()
{
	TArray<FString> ConfigRoots;
	ConfigRoots.AddUnique(AbsolutePath(FPaths::EngineConfigDir()));
	ConfigRoots.AddUnique(AbsolutePath(FPaths::ProjectConfigDir()));
	for (const FString& Root : {FPaths::EngineDir(), FPaths::ProjectDir()})
	{
		for (const FString& ConfigDir : FPaths::GetExtensionDirs(Root, TEXT("Config")))
		{
			ConfigRoots.AddUnique(AbsolutePath(ConfigDir));
		}
	}
	for (const auto& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		ConfigRoots.AddUnique(AbsolutePath(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Config"))));
		const TArray<FString> Extensions = Plugin->GetExtensionBaseDirs();
		for (const FString& Extension : Extensions)
		{
			ConfigRoots.AddUnique(AbsolutePath(FPaths::Combine(Extension, TEXT("Config"))));
		}
	}
	ConfigRoots.Sort();
	return ConfigRoots;
}

TArray<FString> FindConfigFiles(const TArray<FString>& ConfigRoots)
{
	TArray<FString> ConfigFiles;
	for (const FString& Root : ConfigRoots)
	{
		if (IFileManager::Get().DirectoryExists(*Root))
		{
			IFileManager::Get().FindFilesRecursive(ConfigFiles, *Root, TEXT("*.ini"), true, false, false);
		}
	}
	ConfigFiles.Sort();
	return ConfigFiles;
}
} // namespace

namespace Mod::ExportCodeGenerator
{
bool FMetadataOptionsExporter::ReadRedirectConfigHash(FString& OutHash)
{
	FString Input;
	for (const FString& File : FindConfigFiles(GetConfigRoots()))
	{
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *File))
		{
			return false;
		}
		bool bRedirects = false;
		for (const FString& Line : Lines)
		{
			const FString Text = Line.TrimStartAndEnd();
			if (Text.StartsWith(TEXT("[")))
			{
				bRedirects = Text.Equals(TEXT("[CoreRedirects]"), ESearchCase::IgnoreCase);
				if (bRedirects)
				{
					Input += File + TEXT("\n");
				}
			}
			else if (bRedirects && !Text.IsEmpty() && !Text.StartsWith(TEXT(";")))
			{
				Input += Text + TEXT("\n");
			}
		}
	}
	const FTCHARToUTF8 Bytes(*Input);
	FSHAHash Hash;
	FSHA1::HashBuffer(Bytes.Get(), Bytes.Length(), Hash.Hash);
	OutHash = Hash.ToString();
	return true;
}

bool FMetadataOptionsExporter::Export(const FString& Path, FString& OutError)
{
	using Mod::ExportMetadata::FOptions;
	const FString ProjectFile = AbsolutePath(FPaths::GetProjectFilePath());
	if (!IFileManager::Get().FileExists(*ProjectFile))
	{
		OutError = TEXT("An existing project is required to export metadata options.");
		return false;
	}
	const FString Output = AbsolutePath(FPaths::IsRelative(Path) ? FPaths::ProjectDir() / Path : Path);
	if (!FPaths::GetExtension(Output).Equals(TEXT("json"), ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(TEXT("Metadata option output must be a JSON file: %s"), *Output);
		return false;
	}
	const FOptionBinding Bindings[] = {
	    {TEXT("APIScopes"), EOptionKind::APIScope},
	    {TEXT("APIThreads"), EOptionKind::APIThread},
	    {TEXT("APIPermissions"), EOptionKind::APIPermission},
	    {TEXT("APIFailureRules"), EOptionKind::APIFailureRule},
	    {TEXT("EventSourceScopes"), EOptionKind::EventSourceScope},
	    {TEXT("EventPublishRules"), EOptionKind::EventPublishRule},
	};
	const TSharedRef<FJsonObject> Options = MakeShared<FJsonObject>();
	for (const FOptionBinding& Binding : Bindings)
	{
		Options->SetArrayField(Binding.Key, JsonStrings(FOptions::Load(Binding.Kind)));
	}
	TArray<FString> Stages;
	for (const std::string_view Stage : Schema::HookStages)
	{
		Stages.Add(UTF8_TO_TCHAR(Stage.data()));
	}
	Options->SetArrayField(TEXT("HookStages"), JsonStrings(Stages));
	TArray<FString> Authorities;
	for (const std::string_view Authority : Schema::ExtensionAuthorities)
	{
		Authorities.Add(UTF8_TO_TCHAR(Authority.data()));
	}
	Options->SetArrayField(TEXT("ExtensionAuthorities"), JsonStrings(Authorities));
	TArray<FString> UnsubscribeRules;
	for (const std::string_view Rule : Schema::EventUnsubscribeRules)
	{
		UnsubscribeRules.Add(UTF8_TO_TCHAR(Rule.data()));
	}
	Options->SetArrayField(TEXT("EventUnsubscribeRules"), JsonStrings(UnsubscribeRules));
	TArray<FString> Operations;
	for (const Schema::FHookOperationSpec& Operation : Schema::HookOperations)
	{
		Operations.Add(UTF8_TO_TCHAR(Operation.Name));
	}
	Options->SetArrayField(TEXT("HookOperations"), JsonStrings(Operations));

	TMap<FString, FString> Redirects;
	FConfigFile EngineConfig;
	if (!AddFunctionRedirects(FConfigContext::ReadIntoLocalFile(EngineConfig), EngineConfig, TEXT("Engine"), Redirects))
	{
		OutError = TEXT("Cannot load the Engine configuration to export function redirects.");
		return false;
	}
	const auto ConfigRoots = GetConfigRoots();
	TArray<FString> InputFiles;
	InputFiles.Add(ProjectFile);
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		const TArray<FString> Extensions = Plugin->GetExtensionBaseDirs();
		FConfigFile PluginConfig;
		AddFunctionRedirects(FConfigContext::ReadIntoPluginFile(PluginConfig, Plugin->GetBaseDir(), Extensions),
		                     PluginConfig, Plugin->GetName(), Redirects);
		InputFiles.AddUnique(AbsolutePath(Plugin->GetDescriptorFileName()));
	}
	InputFiles.Sort();
	const auto ConfigFiles = FindConfigFiles(ConfigRoots);
	LocateFunctionRedirects(ConfigFiles, Redirects);
	const TSharedRef<FJsonObject> Document = MakeShared<FJsonObject>();
	Document->SetNumberField(TEXT("SchemaVersion"), Schema::SnapshotVersion);
	Document->SetStringField(TEXT("Project"), ProjectFile);
	Document->SetObjectField(TEXT("Options"), Options);
	Document->SetArrayField(TEXT("FunctionRedirects"), JsonFunctionRedirects(Redirects));
	Document->SetArrayField(TEXT("ConfigRoots"), JsonStrings(ConfigRoots));
	Document->SetArrayField(TEXT("InputFiles"), JsonStrings(InputFiles));
	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	if (!FJsonSerializer::Serialize(Document, Writer) ||
	    !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output), true) ||
	    !FFileHelper::SaveStringToFile(Json, *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Cannot write metadata option catalog: %s"), *Output);
		return false;
	}
	UE_LOG(LogTemp, Display, TEXT("Exported shared metadata options to %s"), *Output);
	return true;
}
} // namespace Mod::ExportCodeGenerator
