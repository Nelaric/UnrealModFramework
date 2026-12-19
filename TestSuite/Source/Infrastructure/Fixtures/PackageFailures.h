// Copyright (c) 2026 Nelaric Contributors
/** @file PackageFailures.h
 * @brief Provides fixtures for failed package preparation.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once

#include "Packages.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "ModArchiveInspection.h"

/// Provides package inputs and observations for loader tests.
namespace Mod::Tests::Packages
{
/** @brief Handles case cache for the packages.
 * @return Text result for case cache.
 */
inline FString CaseCache()
{
#if PLATFORM_MAC
	return FPaths::ConvertRelativePathToFull(
	    FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName(), TEXT("ModCache")));
#else
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ModCache"));
#endif
}

/** @brief Checks the case cache for the packages.
 * @param T Automation test base supplied to the packages.
 * @param Cache Cache supplied for the current operation.
 * @return Whether the packages accepted the requested operation.
 */
inline bool CheckCaseCache(FAutomationTestBase& T, const FString& Cache)
{
	return T.TestTrue(TEXT("The test exclusively owns its cache"),
	                  FPaths::IsUnderDirectory(Cache, Env(TEXT("UMF_TEST_CASE_ROOT"))));
}

/** @brief Returns the package probe associated with the packages.
 * @param T Automation test base supplied to the packages.
 * @param C C supplied for the current operation.
 * @return Whether the packages accepted the requested operation.
 */
inline bool PackageProbe(FAutomationTestBase& T, FCandidates& C)
{
	const FString Cache = CaseCache();
	if (!CheckCaseCache(T, Cache))
	{
		return false;
	}
	if (Env(TEXT("UMF_TEST_SEED_PENDING")) == TEXT("1"))
	{
		const FString Pending = Cache / TEXT(".pending-fixture");
		if (!T.TestTrue(TEXT("Create an inert interrupted extraction"),
		                IFileManager::Get().MakeDirectory(*Pending, true)) ||
		    !T.TestTrue(TEXT("Create partial cache bytes"),
		                FFileHelper::SaveStringToFile(TEXT("interrupted fixture"), *(Pending / TEXT("unfinished")))))
		{
			return false;
		}
	}
	const bool bLoaded =
	    Env(TEXT("UMF_TEST_EXERCISE_HOOK")) == TEXT("1") ? Functional(T, TEXT("ModHookRegistration")) : C.Mount(T);
	if (!bLoaded)
	{
		return false;
	}
	const FString Asset = Env(TEXT("UMF_TEST_LOADED_ASSET"));
	if (!Asset.IsEmpty() &&
	    !T.TestNotNull(TEXT("Load the selected target's cooked content"), LoadObject<UObject>(nullptr, *Asset)))
	{
		return false;
	}
	return T.TestTrue(TEXT("Record the actual private cache root"),
	                  FFileHelper::SaveStringToFile(Cache, *Env(TEXT("UMF_TEST_CACHE_ROOT_FILE")),
	                                                FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
}

/** @brief Returns the failure associated with the packages.
 * @param T Automation test base supplied to the packages.
 * @param Case Case supplied for the current operation.
 * @return Whether the packages accepted the requested operation.
 */
inline bool Failure(FAutomationTestBase& T, const FString& Case)
{
	if (Case == TEXT("PackageUnloadWithReference"))
	{
		return Functional(T, Case);
	}
	FCandidates C;
	if (!C.Read(T))
	{
		return false;
	}
	if (Case == TEXT("ResourceLimit"))
	{
		const auto Results = C.Loader.LoadDirectory(C.Directory, C.Policy);
		return T.TestTrue(TEXT("Stop at the scan limit without admitting any package"),
		                  Results.Num() == 1 && Results[0].Error == ELoadError::LimitExceeded &&
		                      Results[0].Detail.Contains(TEXT("scan limit")) &&
		                      C.Loader.GetMountedPackages().IsEmpty());
	}
	if (Case == TEXT("PackageProbe"))
	{
		return PackageProbe(T, C);
	}

	const FString Cache = CaseCache();
	if (!CheckCaseCache(T, Cache))
	{
		return false;
	}
	const FString CacheLeaf = Env(TEXT("UMF_TEST_CACHE_LEAF"));
	const FString ExpectedCode = Env(TEXT("UMF_TEST_LOAD_ERROR"));
	const FString ExpectedDetail = Env(TEXT("UMF_TEST_LOAD_DETAIL"));
	const FString Fault = Env(TEXT("UMF_TEST_CACHE_FAULT"));
	using Err = ELoadError;
	static const TMap<FString, Err> Codes = {
	    {TEXT("InvalidArchive"), Err::InvalidArchive}, {TEXT("Incompatible"), Err::Incompatible},
	    {TEXT("NotSelected"), Err::NotSelected},       {TEXT("IntegrityFailure"), Err::IntegrityFailure},
	    {TEXT("CacheFailure"), Err::CacheFailure},     {TEXT("InvalidContainer"), Err::InvalidContainer},
	    {TEXT("LimitExceeded"), Err::LimitExceeded}};
	const Err* Expected = Codes.Find(ExpectedCode);
	if (!T.TestTrue(TEXT("The test specifies a failure category and diagnostic"),
	                Expected && !ExpectedDetail.IsEmpty()))
	{
		return false;
	}
	if (*Expected == Err::NotSelected)
	{
		// The host payload is unchanged. Only an exact archive pin distinguishes the two files.
		const auto Original = InspectArchive(Env(TEXT("UMF_TEST_CONTROL")));
		if (!T.TestTrue(TEXT("Inspect the original archive for the pin"), Original.IsSuccess()))
		{
			return false;
		}
		C.Policy.Selection.Archives.Add(Original.Package.ModId, Original.Package.ArchiveSha256);
	}
	const FString Leaf = Cache / CacheLeaf;
	auto& Files = IFileManager::Get();
	if (Fault == TEXT("WrongTarget"))
	{
		const FString Poison = Env(TEXT("UMF_TEST_CACHE_POISON"));
		if (!T.TestTrue(TEXT("Use the private poisoned cache fixture"),
		                FPaths::IsUnderDirectory(Leaf, Cache) && !Files.DirectoryExists(*Leaf) &&
		                    FPaths::IsUnderDirectory(Poison, Env(TEXT("UMF_TEST_CASE_ROOT")))) ||
		    !T.TestTrue(TEXT("Seed a complete cache with the wrong architecture's native image"),
		                IPlatformFile::GetPlatformPhysical().CopyDirectoryTree(*Leaf, *Poison, false)))
		{
			return false;
		}
	}
	else if (Fault == TEXT("Blocked"))
	{
		if (!T.TestTrue(TEXT("Use an unoccupied private cache root"),
		                !Files.DirectoryExists(*Cache) && !Files.FileExists(*Cache)) ||
		    !T.TestTrue(TEXT("Prepare the parent of the blocked cache"),
		                Files.MakeDirectory(*FPaths::GetPath(Cache), true)) ||
		    !T.TestTrue(TEXT("Block the cache root"), FFileHelper::SaveStringToFile(TEXT("fixture"), *Cache)))
		{
			return false;
		}
	}

	const auto Rejected = C.Loader.LoadPackage(C.Directory / TEXT("ModA.mod"), C.Policy);
	T.TestEqual(TEXT("Machine-readable rejection"), static_cast<uint8>(Rejected.Error), static_cast<uint8>(*Expected));
	T.TestTrue(*FString::Printf(TEXT("Expected diagnostic %s, got %s"), *ExpectedDetail, *Rejected.Detail),
	           Rejected.Detail.Contains(ExpectedDetail));
	T.TestTrue(TEXT("The rejected input did not leave mounts or a registered root"),
	           C.Loader.GetMountedPackages().IsEmpty() && !FPackageName::MountPointExists(TEXT("/ModA/")));
	TArray<FString> Pending;
	Files.FindFiles(Pending, *(Cache / TEXT(".pending-*")), false, true);
	T.TestTrue(TEXT("Failed preparation left no pending extraction directory"), Pending.IsEmpty());
	if (Fault == TEXT("WrongTarget"))
	{
		T.TestTrue(TEXT("Remove the poison from the private test cache"),
		           FPaths::IsUnderDirectory(Leaf, Cache) && Files.DeleteDirectory(*Leaf, true, true));
	}
	else if (Fault == TEXT("Blocked"))
	{
		T.TestTrue(TEXT("Remove the private cache obstruction"), Files.Delete(*Cache));
	}
	const auto Control = C.Loader.LoadPackage(Env(TEXT("UMF_TEST_CONTROL")), C.Policy);
	return T.TestTrue(*FString::Printf(TEXT("The positive control still mounts after rejection: %s"), *Control.Detail),
	                  Control.IsSuccess() && Control.Package.ModId == TEXT("moda") &&
	                      Control.Package.ArchiveSha256 == Env(TEXT("UMF_TEST_CONTROL_SHA")));
}
} // namespace Mod::Tests::Packages
