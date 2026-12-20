// Copyright (c) 2026 Nelaric Contributors
/** @file HostContentExporter.cpp
 * @brief Exports symbolic host types and on-disk assets without cooking or
 * loading every game asset.
 */
#include "HostContentExporter.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/App.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "ModAssetClassPath.h"
#include "ModPackageFormat.h"
#include "ModPortableContent.h"
#include "PluginDescriptor.h"
#include "ProjectDescriptor.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/CustomVersion.h"
#include "UObject/AnimObjectVersion.h"
#include "UObject/BlueprintsObjectVersion.h"
#include "UObject/Class.h"
#include "UObject/CoreObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PhysicsObjectVersion.h"
#include "UObject/PropertyOptional.h"
#include "UObject/PropertyTypeName.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace Mod::ExportCodeGenerator::HostContent
{
namespace
{
bool CollectVersions(FJsonObject& Contract, FString& OutError)
{
	const auto Engine = MakeShared<FJsonObject>();
	const auto& Version = FEngineVersion::Current();
	Engine->SetStringField(TEXT("engineVersion"), Version.ToString(EVersionComponent::Patch));
	Engine->SetNumberField(TEXT("changelist"), Version.GetChangelist());
	Engine->SetNumberField(TEXT("compatibleChangelist"), FEngineVersion::CompatibleWith().GetChangelist());
	Engine->SetNumberField(TEXT("packageFileUE4"), GPackageFileUEVersion.FileVersionUE4);
	Engine->SetNumberField(TEXT("packageFileUE5"), GPackageFileUEVersion.FileVersionUE5);
	Engine->SetNumberField(TEXT("licenseeVersion"), GPackageFileLicenseeUEVersion);
	Engine->SetNumberField(TEXT("zenVersion"), static_cast<uint32>(EZenPackageVersion::Latest));
	Engine->SetNumberField(TEXT("assetRegistryVersion"), FAssetRegistryVersion::LatestVersion);
	Engine->SetNumberField(TEXT("portableContentVersion"), ModContent::ContentVersion);
	// Core versions apply to every target. Platform-specific plugin
	// versions stay in the full catalog for per-package validation.
	const auto Versions = FCurrentCustomVersions::GetAll();
	const auto Required = MakeShared<FJsonObject>();
	for (const FGuid& Id :
	     {FCoreObjectVersion::GUID, FFrameworkObjectVersion::GUID, FBlueprintsObjectVersion::GUID,
	      FRenderingObjectVersion::GUID, FPhysicsObjectVersion::GUID, FAnimObjectVersion::GUID,
	      FReleaseObjectVersion::GUID, FUE5MainStreamObjectVersion::GUID, FUE5ReleaseStreamObjectVersion::GUID})
	{
		const auto* Registered = Versions.GetVersion(Id);
		if (!Registered)
		{
			OutError = TEXT("Missing engine serialization version ") + Id.ToString();
			return false;
		}
		Required->SetNumberField(Id.ToString(EGuidFormats::DigitsLower), Registered->Version);
	}
	const auto Registered = MakeShared<FJsonObject>();
	for (const FCustomVersion& Entry : Versions.GetAllVersions())
	{
		Registered->SetNumberField(Entry.Key.ToString(EGuidFormats::DigitsLower), Entry.Version);
	}
	Engine->SetObjectField(TEXT("customVersions"), Required);
	Contract.SetObjectField(TEXT("engineContract"), Engine);
	Contract.SetObjectField(TEXT("registeredCustomVersions"), Registered);
	return true;
}

// Type names can omit class constraints. Preserve those constraints
// for nested references without recording native offsets or addresses.
void DescribeReferences(const FProperty& Property, FJsonObject& Field)
{
	if (const auto* Array = CastField<FArrayProperty>(&Property))
	{
		DescribeReferences(*Array->Inner, Field);
	}
	else if (const auto* Set = CastField<FSetProperty>(&Property))
	{
		DescribeReferences(*Set->ElementProp, Field);
	}
	else if (const auto* Optional = CastField<FOptionalProperty>(&Property))
	{
		DescribeReferences(*Optional->GetValueProperty(), Field);
	}
	else if (const auto* Map = CastField<FMapProperty>(&Property))
	{
		const auto Key = MakeShared<FJsonObject>();
		DescribeReferences(*Map->KeyProp, *Key);
		if (!Key->Values.IsEmpty())
		{
			Field.SetObjectField(TEXT("mapKey"), Key);
		}
		DescribeReferences(*Map->ValueProp, Field);
	}
	else if (const auto* Interface = CastField<FInterfaceProperty>(&Property); Interface && Interface->InterfaceClass)
	{
		Field.SetStringField(TEXT("interface"), Interface->InterfaceClass->GetPathName());
	}
	else if (const auto* Reference = CastField<FObjectPropertyBase>(&Property); Reference && Reference->PropertyClass)
	{
		Field.SetStringField(TEXT("objectClass"), Reference->PropertyClass->GetPathName());
		if (const auto* Class = CastField<FClassProperty>(&Property); Class && Class->MetaClass)
		{
			Field.SetStringField(TEXT("metaClass"), Class->MetaClass->GetPathName());
		}
		else if (const auto* SoftClass = CastField<FSoftClassProperty>(&Property); SoftClass && SoftClass->MetaClass)
		{
			Field.SetStringField(TEXT("metaClass"), SoftClass->MetaClass->GetPathName());
		}
	}
}

TSharedRef<FJsonObject> DescribeProperty(const FProperty& Property)
{
	TStringBuilder<128> TypeName;
	TypeName << UE::FPropertyTypeName(&Property);
	const auto Field = MakeShared<FJsonObject>();
	Field->SetStringField(TEXT("name"), Property.GetName());
	Field->SetStringField(TEXT("type"), TypeName.ToString());
	Field->SetNumberField(TEXT("dim"), Property.ArrayDim);
	constexpr auto SerializedFlags = CPF_Transient | CPF_Deprecated | CPF_SkipSerialization | CPF_InstancedReference |
	                                 CPF_ContainsInstancedReference | CPF_Parm | CPF_ReturnParm | CPF_OutParm |
	                                 CPF_ReferenceParm | CPF_ConstParm | CPF_RequiredParm;
	const auto Flags = static_cast<unsigned long long>(Property.GetPropertyFlags() & SerializedFlags);
	Field->SetStringField(TEXT("flags"), FString::Printf(TEXT("%016llx"), Flags));
	DescribeReferences(Property, *Field);
	return Field;
}

TSharedRef<FJsonObject> DescribeEnum(const UEnum& Type, bool bSharedGameType)
{
	const auto Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("kind"), TEXT("Enum"));
	if (bSharedGameType)
	{
		Schema->SetBoolField(TEXT("sharedGameType"), true);
	}
	const auto Values = MakeShared<FJsonObject>();
	for (int32 Index = 0; Index < Type.NumEnums(); ++Index)
	{
		// Decimal strings preserve enum values beyond double precision.
		Values->SetStringField(Type.GetNameByIndex(Index).ToString(), LexToString(Type.GetValueByIndex(Index)));
	}
	Schema->SetObjectField(TEXT("values"), Values);
	return Schema;
}

TSharedRef<FJsonObject> DescribeType(const UStruct& Type, bool bSharedGameType)
{
	const auto Schema = MakeShared<FJsonObject>();
	const auto* Function = Cast<UFunction>(&Type);
	Schema->SetStringField(TEXT("kind"), Function             ? TEXT("Function")
	                                     : Type.IsA<UClass>() ? TEXT("Class")
	                                                          : TEXT("Struct"));
	if (const UStruct* Super = Type.GetSuperStruct())
	{
		Schema->SetStringField(TEXT("super"), Super->GetPathName());
	}
	if (bSharedGameType)
	{
		Schema->SetBoolField(TEXT("sharedGameType"), true);
	}
	if (Function)
	{
		Schema->SetNumberField(TEXT("functionFlags"), static_cast<uint32>(Function->FunctionFlags));
	}
	else
	{
		Schema->SetStringField(TEXT("schemaHash"), LexToString(Type.GetSchemaHash(true)));
		if (const auto* Struct = Cast<UScriptStruct>(&Type))
		{
			constexpr uint32 Serialization = STRUCT_Atomic | STRUCT_Immutable | STRUCT_SerializeNative |
			                                 STRUCT_PostSerializeNative | STRUCT_SerializeFromMismatchedTag;
			Schema->SetNumberField(TEXT("serializationFlags"), Struct->StructFlags & Serialization);
		}
	}
	TArray<TSharedPtr<FJsonValue>> Fields;
	// The property chain starts at the derived class. Emit each
	// base property only on its declaring type.
	for (const FProperty* Field = Type.PropertyLink; Field; Field = Field->PropertyLinkNext)
	{
		if (!Field->IsEditorOnlyProperty() && Field->GetOwnerStruct() == &Type)
		{
			Fields.Add(MakeShared<FJsonValueObject>(DescribeProperty(*Field)));
		}
	}
	Schema->SetArrayField(TEXT("properties"), MoveTemp(Fields));
	return Schema;
}

// Only unconditional project modules establish the shared identity.
// Optional plugins, including the framework and its extensions, stay
// available in the full script catalog for target-specific lookup.
TSet<FString> SharedGamePackages()
{
	TSet<FString> Result;
	if (const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject())
	{
		for (const auto& Module : Project->Modules)
		{
			if ((Module.Type == EHostType::Runtime || Module.Type == EHostType::RuntimeAndProgram) &&
			    Module.LoadingPhase != ELoadingPhase::None && !Module.bHasExplicitPlatforms &&
			    Module.PlatformAllowList.IsEmpty() && Module.PlatformDenyList.IsEmpty() &&
			    Module.TargetAllowList.IsEmpty() && Module.TargetDenyList.IsEmpty() &&
			    Module.TargetConfigurationAllowList.IsEmpty() && Module.TargetConfigurationDenyList.IsEmpty() &&
			    Module.GameTargetAllowList.IsEmpty() && Module.GameTargetDenyList.IsEmpty())
			{
				Result.Add(TEXT("/Script/") + Module.Name.ToString());
			}
		}
	}
	return Result;
}

bool PublicScriptObject(const UObject& Object)
{
	for (const UObject* Parent = &Object; Parent && !Parent->IsA<UPackage>(); Parent = Parent->GetOuter())
	{
		if (!Parent->HasAnyFlags(RF_Public) ||
		    Parent->HasAnyFlags(RF_NewerVersionExists | RF_BeginDestroyed | RF_FinishDestroyed))
		{
			return false;
		}
	}
	if (const auto* Function = Cast<UFunction>(&Object); Function && Function->HasAnyFunctionFlags(FUNC_EditorOnly))
	{
		return false;
	}
	return !IsEditorOnlyObject(&Object);
}

bool CollectScripts(FJsonObject& Contract, FString& OutError)
{
	FRuntimeScriptPackages Packages;
	FindAllRuntimeScriptPackages(Packages);
	const auto Game = SharedGamePackages();
	const auto Scripts = MakeShared<FJsonObject>();
	const auto Schemas = MakeShared<FJsonObject>();
	const auto Serializers = MakeShared<FJsonObject>();
	TSet<uint64> Ids;
	TArray<UObject*> Objects;
	for (UPackage* Package : Packages.Script)
	{
		if (Package->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer))
		{
			continue;
		}
		const bool bShared = Game.Contains(Package->GetName());
		Objects.Reset();
		GetObjectsWithOuter(Package, Objects, true);
		Objects.Add(Package);
		for (const UObject* Object : Objects)
		{
			if (Object != Package && !PublicScriptObject(*Object))
			{
				continue;
			}
			const FString Path = Object->GetPathName();
			const uint64 Index = FPackageObjectIndex::FromScriptPath(Path).Value();
			bool bDuplicate = false;
			Ids.Add(Index, &bDuplicate);
			if (bDuplicate)
			{
				OutError = TEXT("Duplicate host script import identity for ") + Path;
				return false;
			}
			// Hexadecimal text preserves all 62 hash bits, including
			// identities of default objects and subobjects.
			Scripts->SetStringField(Path, FString::Printf(TEXT("%016llx"), static_cast<unsigned long long>(Index)));
			if (const auto* Enum = Cast<UEnum>(Object))
			{
				Schemas->SetObjectField(Path, DescribeEnum(*Enum, bShared));
			}
			else if (const auto* Type = Cast<UStruct>(Object))
			{
				Schemas->SetObjectField(Path, DescribeType(*Type, bShared));
				if (const auto* Struct = Cast<UScriptStruct>(Type))
				{
					const bool bNative = (Struct->StructFlags & STRUCT_SerializeNative) != 0;
					const bool bBinary = (Struct->StructFlags & STRUCT_Immutable) != 0;
					Serializers->SetStringField(Path, bNative   ? TEXT("NativeStruct")
					                                  : bBinary ? TEXT("BinaryStruct")
					                                            : TEXT("ReflectedStruct"));
				}
				else if (Type->IsA<UClass>())
				{
					// Known fields cannot rule out custom serialization.
					Serializers->SetStringField(Path, TEXT("ClassAdapter"));
				}
			}
		}
	}
	Contract.SetObjectField(TEXT("scriptObjectCatalog"), Scripts);
	Contract.SetObjectField(TEXT("reflectionSchemas"), Schemas);
	Contract.SetObjectField(TEXT("serializationSchemas"), Serializers);
	return true;
}

// A plugin available to the Editor may be absent from every cooked build.
// Test the descriptor, project override and module on the same target.
bool CanSupplyGameContent(const IPlugin& Plugin)
{
	const FPluginDescriptor& Descriptor = Plugin.GetDescriptor();
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	const int32 Index = Project ? Project->FindPluginReferenceIndex(Plugin.GetName()) : INDEX_NONE;
	const FPluginReferenceDescriptor* Reference = Index != INDEX_NONE ? &Project->Plugins[Index] : nullptr;
	const FString Game = FApp::GetProjectName();
	for (const auto& Target : PackageWire::SupportedCookTargets)
	{
		if (!PackageWire::SupportsPortableTarget(Target))
		{
			continue;
		}
		const FString Platform(Target.Platform);
		if (!Descriptor.SupportsTargetPlatform(Platform) ||
		    (Reference &&
		     (!Reference->IsEnabledForPlatform(Platform) || !Reference->IsSupportedTargetPlatform(Platform))))
		{
			continue;
		}
		for (const auto Type : {EBuildTargetType::Game, EBuildTargetType::Client})
		{
			if (Reference && !Reference->IsEnabledForTarget(Type))
			{
				continue;
			}
			const FString Name = Type == EBuildTargetType::Game ? Game : Game + TEXT("Client");
			for (const auto Configuration :
			     {EBuildConfiguration::Development, EBuildConfiguration::Shipping, EBuildConfiguration::Test,
			      EBuildConfiguration::DebugGame, EBuildConfiguration::Debug})
			{
				if (Reference && !Reference->IsEnabledForTargetConfiguration(Configuration))
				{
					continue;
				}
				// Content-only plugins have no runtime module to compile.
				if (Descriptor.Modules.IsEmpty() ||
				    Descriptor.Modules.ContainsByPredicate(
				        [&](const FModuleDescriptor& Module)
				        { return Module.IsCompiledInConfiguration(Platform, Configuration, Name, Type, false, true); }))
				{
					return true;
				}
			}
		}
	}
	return false;
}

// Keep catalog roots separate from the project Blueprint authoring roots.
// Engine plugin assets may be imported without exporting their APIs.
TArray<FString> CatalogRoots(const TArray<FString>& ProjectRoots)
{
	TArray<FString> Paths{TEXT("/Engine")};
	if (ProjectRoots.Contains(TEXT("/Game")))
	{
		Paths.Add(TEXT("/Game"));
	}
	for (const auto& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
	{
		if (!Plugin->IsMounted() || Plugin->GetType() == EPluginType::Mod || !CanSupplyGameContent(*Plugin))
		{
			continue;
		}
		const FString Mount = Plugin->GetMountedAssetPath();
		if (!Mount.EndsWith(TEXT("/")) || !FPackageName::MountPointExists(Mount))
		{
			continue;
		}
		// Package roots carry a trailing separator. Plugin directories
		// normally do not, and IsSamePath preserves that difference.
		FString MountedPath = FPackageName::GetContentPathForPackageRoot(Mount);
		FString PluginPath = Plugin->GetContentDir();
		FPaths::NormalizeDirectoryName(MountedPath);
		FPaths::NormalizeDirectoryName(PluginPath);
		if (MountedPath.IsEmpty() || !FPaths::IsSamePath(MountedPath, PluginPath))
		{
			continue;
		}
		const FString Root = Mount.LeftChop(1);
		if (Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine || ProjectRoots.Contains(Root))
		{
			Paths.AddUnique(Root);
		}
	}
	Paths.Sort();
	return Paths;
}

bool IsCatalogAsset(const FAssetData& Asset)
{
	if (!Asset.IsValid() || !Asset.IsTopLevelAsset() || Asset.IsRedirector() || !Asset.AssetClassPath.IsValid())
	{
		return false;
	}
	const FString Name = Asset.PackageName.ToString();
	if (Name.StartsWith(TEXT("/Engine/Editor")) || Name.StartsWith(TEXT("/Engine/VREditor")) ||
	    Name.Contains(TEXT("/Editor/")) || Name.Contains(TEXT("/Developer/")) || Name.Contains(TEXT("/Developers/")) ||
	    Name.Contains(TEXT("/Transient/")))
	{
		return false;
	}
	// A runtime plugin can also own editor modules. Look up only already
	// registered packages, without resolving or loading the asset class.
	const UPackage* ClassPackage = FindPackage(nullptr, *Asset.AssetClassPath.GetPackageName().ToString());
	return !ClassPackage || !ClassPackage->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer);
}

// Record direct, hard game dependencies once per package. The registry
// can contain private packages that are not valid import targets.
void AddGameDependencies(IAssetRegistry& Registry, FName Package, const TSet<FName>& Visible, FJsonObject& Item)
{
	using namespace UE::AssetRegistry;
	TArray<FName> Dependencies;
	Registry.GetDependencies(Package, Dependencies, EDependencyCategory::Package,
	                         EDependencyQuery::Hard | EDependencyQuery::Game);
	Dependencies.Sort(FNameLexicalLess());
	TArray<TSharedPtr<FJsonValue>> Paths;
	FName Previous;
	for (FName Dependency : Dependencies)
	{
		if (Dependency != Previous && Dependency != Package && Visible.Contains(Dependency))
		{
			Paths.Add(MakeShared<FJsonValueString>(Dependency.ToString()));
		}
		Previous = Dependency;
	}
	if (!Paths.IsEmpty())
	{
		Item.SetArrayField(TEXT("gameDependencies"), MoveTemp(Paths));
	}
}

bool CollectAssets(IAssetRegistry& Registry, const TArray<FString>& Roots, FJsonObject& Contract, FString& OutError)
{
	// Commandlets need not have run an initial asset scan. Reuse the
	// registry's existing on-disk index where available.
	const TArray<FString> Paths = CatalogRoots(Roots);
	Registry.ScanPathsSynchronous(Paths, false);
	FARFilter Filter;
	for (const FString& Root : Paths)
	{
		Filter.PackagePaths.Add(FName(*Root));
	}
	Filter.bIncludeOnlyOnDiskAssets = true;
	Filter.bRecursivePaths = true;
	Filter.WithoutPackageFlags = PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable |
	                             PKG_AccessSpecifierEpicInternal | PKG_ForDiffing | PKG_TransientFlags |
	                             PKG_PlayInEditor | PKG_ServerSideOnly | PKG_ContainsNoAsset;
	TArray<FAssetData> Assets;
	if (!Registry.GetAssets(Filter, Assets))
	{
		OutError = TEXT("Could not enumerate saved assets for the host content contract.");
		return false;
	}
	Assets.RemoveAll([](const FAssetData& Asset) { return !IsCatalogAsset(Asset); });
	Assets.Sort(
	    [](const FAssetData& Left, const FAssetData& Right)
	    {
		    return Left.PackageName == Right.PackageName ? Left.AssetName.LexicalLess(Right.AssetName)
		                                                 : Left.PackageName.LexicalLess(Right.PackageName);
	    });
	TSet<FName> Visible;
	Visible.Reserve(Assets.Num());
	for (const FAssetData& Asset : Assets)
	{
		Visible.Add(Asset.PackageName);
	}
	FName PreviousPackage;
	const auto Catalog = MakeShared<FJsonObject>();
	const auto Classes = MakeShared<FJsonObject>();
	const auto& Schemas = Contract.GetObjectField(TEXT("reflectionSchemas"));
	for (const FAssetData& Asset : Assets)
	{
		const FString PackageName = Asset.PackageName.ToString();
		const FString ObjectPath = Asset.GetObjectPathString();
		if (Catalog->HasField(ObjectPath))
		{
			continue;
		}
		// The registry may still name a class from an older engine module.
		// Preserve the asset path and keep unresolved records for diagnostics.
		FString ClassPath = Asset.AssetClassPath.ToString();
		FString Resolved = ModContent::AssetClasses::ResolveNativeClass(ClassPath, Contract);
		if (!Resolved.IsEmpty())
		{
			ClassPath = MoveTemp(Resolved);
		}
		const auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("class"), ClassPath);
		Item->SetStringField(TEXT("package"), PackageName);
		FString Generated;
		if (Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, Generated))
		{
			const FString ClassObject = FPackageName::ExportTextPathToObjectPath(Generated);
			if (ClassObject.StartsWith(PackageName + TEXT("."), ESearchCase::CaseSensitive) &&
			    !ClassObject.Contains(TEXT(":")))
			{
				Item->SetStringField(TEXT("generatedClass"), ClassObject);
			}
		}
		if (PreviousPackage != Asset.PackageName)
		{
			AddGameDependencies(Registry, Asset.PackageName, Visible, *Item);
			PreviousPackage = Asset.PackageName;
		}
		if (const auto Package = Registry.GetAssetPackageDataCopy(Asset.PackageName))
		{
			const auto Hash = Package->GetPackageSavedHash();
			if (!Hash.IsZero())
			{
				Item->SetStringField(TEXT("savedHash"), LexToString(Hash));
			}
		}
		Catalog->SetObjectField(ObjectPath, Item);
		Classes->SetBoolField(ClassPath, Schemas->HasField(ClassPath));
	}
	Contract.SetObjectField(TEXT("assetClassCatalog"), Classes);
	Contract.SetObjectField(TEXT("hostAssetCatalog"), Catalog);
	return true;
}

void CollectPlatformProfiles(FJsonObject& Contract)
{
	const auto Profiles = MakeShared<FJsonObject>();
	for (const auto& Target : PackageWire::SupportedCookTargets)
	{
		if (!PackageWire::SupportsPortableTarget(Target))
		{
			continue;
		}
		const FString Platform(Target.Platform);
		const TCHAR* IniPlatform = Platform == TEXT("Win64") ? TEXT("Windows") : Target.Platform;
		const auto Profile = MakeShared<FJsonObject>();
		Profile->SetStringField(TEXT("architecture"), Target.Architecture);
		Profile->SetStringField(TEXT("cookPlatform"), Target.CookPlatform);
		// Read configuration without loading SDKs or target modules
		// for platforms other than the running Editor.
		FConfigFile Game;
		bool bIoStore = true;
		if (FConfigCacheIni::LoadLocalIniFile(Game, TEXT("Game"), true, IniPlatform))
		{
			Game.GetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bUseIoStore"), bIoStore);
			Profile->SetStringField(TEXT("packageBackend"), bIoStore ? TEXT("IoStore") : TEXT("Pak"));
		}
		FConfigFile Engine;
		if (FConfigCacheIni::LoadLocalIniFile(Engine, TEXT("Engine"), true, IniPlatform))
		{
			const bool bMobile = Platform == TEXT("Android") || Platform == TEXT("IOS");
			const FString Section =
			    bMobile ? FString::Printf(TEXT("/Script/%sRuntimeSettings.%sRuntimeSettings"), IniPlatform, IniPlatform)
			            : FString::Printf(TEXT("/Script/%sTargetPlatform.%sTargetSettings"), IniPlatform, IniPlatform);
			for (const TCHAR* Key : {TEXT("TargetedRHIs"), TEXT("D3D12TargetedShaderFormats"),
			                         TEXT("D3D11TargetedShaderFormats"), TEXT("VulkanTargetedShaderFormats")})
			{
				TArray<FString> Formats;
				if (Engine.GetArray(*Section, Key, Formats))
				{
					TArray<TSharedPtr<FJsonValue>> Names;
					for (const FString& Format : Formats)
					{
						Names.Add(MakeShared<FJsonValueString>(Format));
					}
					Profile->SetArrayField(Key, MoveTemp(Names));
				}
			}
			for (const TCHAR* Key : {TEXT("bSupportsVulkan"), TEXT("bSupportsVulkanSM5"), TEXT("bBuildForES31"),
			                         TEXT("bSupportsMetal"), TEXT("bSupportsMetalMRT"), TEXT("bEnableRayTracing")})
			{
				bool bEnabled = false;
				if (Engine.GetBool(*Section, Key, bEnabled))
				{
					Profile->SetBoolField(Key, bEnabled);
				}
			}
		}
		Profiles->SetObjectField(Platform, Profile);
	}
	Contract.SetObjectField(TEXT("platformProfiles"), Profiles);
}
} // namespace

bool IsEnabled()
{
	// Use the same project file as ModTool, even during a live Editor
	// session where the developer may just have changed the setting.
	FConfigFile Config;
	bool bEnabled = false;
	Config.Read(FPaths::ProjectConfigDir() / TEXT("DefaultGameMod.ini"));
	return Config.GetBool(TEXT("ModSDK"), TEXT("bEnableCrossPlatformMod"), bEnabled) && bEnabled;
}

bool Export(IAssetRegistry& Registry, const TArray<FString>& Roots, FJsonObject& Document, FString& OutError)
{
	check(IsInGameThread());
	const auto Contract = MakeShared<FJsonObject>();
	Contract->SetStringField(TEXT("format"), TEXT("UMF.HostContentContract"));
	Contract->SetNumberField(TEXT("schemaVersion"), 1);
	// Only the running game can confirm which types, shaders and
	// assets survived cooking and linking for its platform.
	Contract->SetBoolField(TEXT("requiresRuntimeValidation"), true);
	if (!CollectVersions(*Contract, OutError) || !CollectScripts(*Contract, OutError) ||
	    !CollectAssets(Registry, Roots, *Contract, OutError))
	{
		return false;
	}
	CollectShaders(*Contract);
	CollectPlatformProfiles(*Contract);
	Document.SetObjectField(TEXT("hostContentContract"), Contract);
	return true;
}
} // namespace Mod::ExportCodeGenerator::HostContent
