// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortablePreparation.cpp
 * @brief Specializes one approved archive before the loader publishes any
 * native mount.
 */
#include "ModPortablePreparation.h"

#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "ModContentWriter.h"
#include "ModDerivedData.h"
#include "ModPackageFormat.h"
#include "ModResourceGraph.h"
#include "Serialization/CustomVersion.h"

namespace Mod::Loader::Private
{
namespace PortablePreparation
{
using namespace ModContent;

// Change this whenever emitted bytes or the interpretation of a native package changes.
constexpr TCHAR WriterRevision[] = TEXT("UMF.UE5.6.Native.1");
// The container index has a separate lifetime from the serialized
// packages. Rebuild old IoStore tables without rebuilding their inputs.
constexpr TCHAR IoStoreRevision[] = TEXT("UMF.UE5.6.IoStore.2");
constexpr int32 MaxHostReferences = 262144;
constexpr int64 MaxPathCharacters = 16 * 1024 * 1024;

// Class and superclass references identify top-level objects, including
// imported parents whose defining package is not a native script package.
FString ClassPath(const FPortablePackage& Package, int32 Ref)
{
	if (Ref > 0)
	{
		const FPortableExport& Type = Package.Exports[Ref - 1];
		return Type.Outer ? FString() : Package.PackageName + TEXT(".") + Type.ObjectName;
	}
	if (Ref < 0)
	{
		const FPortableImport& Type = Package.Imports[-Ref - 1];
		if (Type.Outer < 0)
		{
			const FPortableImport& Owner = Package.Imports[-Type.Outer - 1];
			if (!Owner.Outer)
			{
				return Owner.ObjectName + TEXT(".") + Type.ObjectName;
			}
		}
	}
	return {};
}

/** @brief Object availability depends on the running host and is always
 * checked again on a cache hit.
 */
bool CollectHostImports(const FPortablePackage& Package, const FString& Root, FPreparedPackage& Out, int64& PathBudget,
                        FString& Error)
{
	TArray<FString> Scripts;
	Scripts.Reserve(Package.Imports.Num());
	for (const FPortableImport& Import : Package.Imports)
	{
		FString Path;
		if (!Import.Outer)
		{
			if (Import.ObjectName.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
			{
				Path = Import.ObjectName;
			}
			else if (!Import.ObjectName.StartsWith(Root, ESearchCase::CaseSensitive))
			{
				Out.HostPackages.Add(Import.ObjectName);
			}
		}
		else
		{
			// DecodeContent has already verified every outer and its topological order.
			const FString& Parent = Scripts[-Import.Outer - 1];
			if (!Parent.IsEmpty())
			{
				const bool bSubobject = Parent.Contains(TEXT(".")) && !Parent.Contains(TEXT(":"));
				Path = Parent + (bSubobject ? TEXT(":") : TEXT(".")) + Import.ObjectName;
			}
		}
		PathBudget -= Path.Len() + (Import.Outer == 0 ? Import.ObjectName.Len() : 0);
		if (PathBudget < 0 || Path.Len() > 4096 ||
		    Out.ScriptObjects.Num() + Out.HostPackages.Num() >= MaxHostReferences)
		{
			Error = TEXT("The portable host reference table is too large.");
			return false;
		}
		if (!Path.IsEmpty())
		{
			FString Type = Import.ClassPackage + TEXT(".") + Import.ClassName;
			const FString* Existing = Out.ScriptObjects.Find(Path);
			if (Existing && !Existing->Equals(Type, ESearchCase::CaseSensitive))
			{
				Error = TEXT("Conflicting imported script types for ") + Path;
				return false;
			}
			if (!Existing)
			{
				PathBudget -= Type.Len();
				if (PathBudget < 0)
				{
					Error = TEXT("The script type names exceed the preparation limit.");
					return false;
				}
				Out.ScriptObjects.Add(Path, MoveTemp(Type));
			}
		}
		Scripts.Add(MoveTemp(Path));
	}
	for (const FString& Reference : Package.SoftReferences)
	{
		if (!Reference.StartsWith(Root, ESearchCase::CaseSensitive))
		{
			PathBudget -= Reference.Len();
			if (PathBudget < 0)
			{
				Error = TEXT("The host dependency names exceed the preparation limit.");
				return false;
			}
			if (Reference.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
			{
				// Soft references are package names, never object paths.
				Out.ScriptObjects.Add(Reference, TEXT("/Script/CoreUObject.Package"));
			}
			else
			{
				Out.HostPackages.Add(Reference);
			}
		}
	}
	for (const auto& Export : Package.Exports)
	{
		if (Export.Class >= 0 || Export.Outer || !Export.ObjectName.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive) ||
		    (Export.ObjectFlags & RF_ClassDefaultObject))
		{
			continue;
		}
		const FPortableImport& Type = Package.Imports[-Export.Class - 1];
		if (!Type.ObjectName.EndsWith(TEXT("GeneratedClass"), ESearchCase::CaseSensitive))
		{
			continue;
		}
		FGeneratedClassBinding Binding{ClassPath(Package, Export.Super), ClassPath(Package, Export.Class)};
		PathBudget -=
		    Package.PackageName.Len() + Export.ObjectName.Len() + 1 + Binding.Parent.Len() + Binding.Metaclass.Len();
		if (PathBudget < 0 || Binding.Parent.IsEmpty() || Binding.Metaclass.IsEmpty())
		{
			Error = TEXT("Invalid or oversized generated class binding for ") + Export.ObjectName;
			return false;
		}
		Out.GeneratedClasses.Add(Package.PackageName + TEXT(".") + Export.ObjectName, MoveTemp(Binding));
	}
	if (Out.GeneratedClasses.Num() + Out.ScriptObjects.Num() + Out.HostPackages.Num() > MaxHostReferences)
	{
		Error = TEXT("The portable host dependency closure exceeds the loader limit.");
		return false;
	}
	return true;
}

bool PrepareKeys(const FPortableContent& Graph, const FModPlatformProfile& Profile, FPreparationBudget Budget,
                 FPreparedPackage& Package, FArtifactKey& Key, TArray<FString>& Packages, FString& Error)
{
	const FString Root = TEXT("/") + Graph.PluginName + TEXT("/");
	// Check protocol compatibility even if every package comes from a previous process.
	const auto Registered = FCurrentCustomVersions::GetAll();
	const FString Layout =
	    CacheKey({WriterRevision, Graph.ContractDigest, FEngineVersion::Current().ToString(), Profile.Platform,
	              Profile.Architecture, Profile.bIoStore ? TEXT("Zen") : TEXT("Legacy")});
	if (Layout.IsEmpty())
	{
		Error = TEXT("Cannot compute the native serialization identity.");
		return false;
	}
	Key.ContractDigest = Graph.ContractDigest;
	Key.TargetKey = CacheKey({Layout, Profile.RHI, Profile.ShaderFormat, Profile.ShaderPlatform, Profile.FeatureLevel,
	                          LexToString(Profile.bSharedShaderCode)});
	Key.bIoStore = Profile.bIoStore;
	Key.BuilderVersion = Profile.bIoStore ? IoStoreRevision : WriterRevision;
	Packages.Reserve(Graph.Packages.Num());
	int64 PathBudget = MaxPathCharacters;
	for (const FPortablePackage& Source : Graph.Packages)
	{
		if (Budget.IsExpired())
		{
			Error = TEXT("Timed out before native package generation.");
			return false;
		}
		for (const auto& Required : Source.CustomVersions)
		{
			const auto* Version = Registered.GetVersion(Required.Key);
			if (!Version || Version->Version != Required.Version)
			{
				Error = TEXT("Unsupported serialization version ") + Required.Key.ToString() + TEXT(" in ") +
				        Source.PackageName;
				return false;
			}
		}
		if (!CollectHostImports(Source, Root, Package, PathBudget, Error))
		{
			return false;
		}
		const FString Resources = ComputePackageResourceKey(Source, Profile, Error);
		if (Resources.IsEmpty())
		{
			return false;
		}
		const FString PackageDigest = PortablePackageDigest(Source);
		const FString PackageKey = CacheKey({Layout, PackageDigest, Resources});
		if (PackageDigest.IsEmpty() || PackageKey.IsEmpty())
		{
			Error = TEXT("Cannot determine the package identity of ") + Source.PackageName;
			return false;
		}
		Packages.Add(PackageKey);
	}
	// The graph validator enforces package name order. Each digest covers all of its dependency edges.
	Key.PackageKey = CacheKey(Packages);
	return true;
}
} // namespace PortablePreparation

bool DecodePortableContent(FPreparedPackage& Package, FLoadResult& Result, FPreparationBudget Budget,
                           ModContent::FPortableContent& Content)
{
	using namespace PortablePreparation;
	auto Reject = [&](ELoadError Code, FString Reason)
	{
		return Budget.IsExpired() ? Fail(Result, ELoadError::TimedOut, TEXT("Portable content preparation expired."))
		                          : Fail(Result, Code, MoveTemp(Reason));
	};
	const auto* Target = PackageWire::FindHostTarget();
	if (!Target || !Package.PortableContent || Budget.IsExpired())
	{
		return Reject(ELoadError::Incompatible, TEXT("Missing portable input or unsupported host target."));
	}
	FString Error;
	if (!DecodeContent(*Package.PortableContent, Package.PluginName, Content, Error))
	{
		return Reject(ELoadError::InvalidArchive, MoveTemp(Error));
	}
	Package.PortableContent.Reset();
	const FEngineVersion& Engine = FEngineVersion::Current();
	if (Engine.GetMajor() != 5 || Engine.GetMinor() != 6 || Content.Changelist != Engine.GetChangelist())
	{
		return Reject(ELoadError::Incompatible, TEXT("No matching native writer for this package protocol."));
	}
	return true;
}

bool PreparePortableContent(FPreparedPackage& Package, ModContent::FPortableContent& Content, FLoadResult& Result,
                            FPreparationBudget Budget, const ModContent::FModPlatformProfile& Host)
{
	using namespace PortablePreparation;
	auto Reject = [&](ELoadError Code, FString Reason)
	{
		return Budget.IsExpired() ? Fail(Result, ELoadError::TimedOut, TEXT("Portable content preparation expired."))
		                          : Fail(Result, Code, MoveTemp(Reason));
	};
	const auto* Target = PackageWire::FindHostTarget();
	if (!Target || Budget.IsExpired())
	{
		return Reject(ELoadError::Incompatible, TEXT("Unsupported portable host target."));
	}
	FString Error;
	FModPlatformProfile Profile = Host;
	Profile.Platform = Target->Platform;
	Profile.Architecture = Target->Architecture;
	Profile.bIoStore = Package.Backend == EBackend::IoStore;
	Profile.ContractDigest = Content.ContractDigest;
	FArtifactKey Key;
	Key.ArchiveSha256 = Result.Package.ArchiveSha256.ToLower();
	Key.IsCancelled = [Budget]() { return Budget.IsExpired(); };
	TArray<FString> PackageKeys;
	if (!PrepareKeys(Content, Profile, Budget, Package, Key, PackageKeys, Error))
	{
		return Reject(ELoadError::Incompatible, MoveTemp(Error));
	}

	auto Build = [&](FArchive& Pak, FArchive* Toc, FArchive* Data, FString& Why)
	{
		return WriteContent(Content, Profile, Result.Package.DisplayName, PackageKeys, Pak, Toc, Data, Key.IsCancelled,
		                    Why);
	};
	FString Root;
	if (!PrepareArtifact(Key, Build, Root, Error) || Budget.IsExpired())
	{
		return Reject(ELoadError::CacheFailure, MoveTemp(Error));
	}
	Package.StageRoot = MoveTemp(Root);
	FNativeContainer& Container = Package.Containers.AddDefaulted_GetRef();
	Container.PakPath = Package.StageRoot / TEXT("Content.pak");
	if (Profile.bIoStore)
	{
		Container.TocPath = Package.StageRoot / TEXT("Content.utoc");
	}
	return true;
}
} // namespace Mod::Loader::Private
