// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "Packages.h"
namespace Mod::Tests::Packages
{
inline bool Failure(FAutomationTestBase& T, const FString& Case)
{
	if (Case == TEXT("PackageUnloadWithReference"))
		return Functional(T, Case);
	FCandidates C;
	if (!C.Read(T))
		return false;
	const FString Src = C.Directory / TEXT("ModA.mod");
	using Err = ELoadError;
	if (Case == TEXT("ResourceLimit"))
	{
		auto R = C.Loader.LoadDirectory(C.Directory, C.Policy);
		return T.TestTrue(TEXT("Stop at bounded candidate limit without admitting any package"),
		                  R.Num() == 1 && R[0].Error == Err::LimitExceeded &&
		                      R[0].Detail.Contains(TEXT("scan limit")) &&
		                      !C.Loader.PinMountedPackage(TEXT("moda")).IsValid());
	}
	static const TMap<FString, TPair<Err, FString>> Expected = {
	    {TEXT("InvalidArchiveHeader"), {Err::InvalidArchive, TEXT("header")}},
	    {TEXT("TruncatedArchive"), {Err::InvalidArchive, TEXT("header")}},
	    {TEXT("UnsupportedArchiveVersion"), {Err::InvalidArchive, TEXT("header")}},
	    {TEXT("InvalidManifest"), {Err::InvalidArchive, TEXT("identity")}},
	    {TEXT("InvalidPackageRoot"), {Err::InvalidArchive, TEXT("identity")}},
	    {TEXT("InvalidIndex"), {Err::InvalidArchive, TEXT("range")}},
	    {TEXT("InvalidPayloadDigest"), {Err::IntegrityFailure, TEXT("digest")}},
	    {TEXT("IncompatibleEngine"), {Err::Incompatible, TEXT("UE build")}},
	    {TEXT("IncompatiblePlatform"), {Err::Incompatible, TEXT("platform")}},
	    {TEXT("IncompatibleArchitecture"), {Err::Incompatible, TEXT("architecture")}},
	    {TEXT("IncompatibleContract"), {Err::Incompatible, TEXT("incompatible extension")}},
	    {TEXT("InvalidCookReceipt"), {Err::InvalidArchive, TEXT("cook receipt disagrees")}},
	    {TEXT("UntrustedArchive"), {Err::Untrusted, TEXT("SHA-256")}},
	    {TEXT("CorruptedCache"), {Err::CacheFailure, TEXT("existing mod cache")}},
	    {TEXT("CacheExtractionFailure"), {Err::CacheFailure, TEXT("cache root")}}};
	auto* Wanted = Expected.Find(Case);
	if (!Wanted)
		return false;
	if (Case == TEXT("UntrustedArchive"))
		C.Policy.TrustedPackageSha256.Reset();
	const FString Cache = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ModCache"));
	const FString Leaf = Cache / Env(TEXT("UMF_TEST_HASH_MODA"));
	auto& FS = IFileManager::Get();
	const bool Corrupt = Case == TEXT("CorruptedCache"), Block = Case == TEXT("CacheExtractionFailure");
	if (Corrupt || Block)
	{
		if (!T.TestTrue(TEXT("Case exclusively owns target cache"),
		                FPaths::IsUnderDirectory(Cache, Env(TEXT("UMF_TEST_CASE_ROOT"))) &&
		                    !FS.DirectoryExists(*Cache) && !FS.FileExists(*Cache)))
			return false;
		FS.MakeDirectory(*FPaths::GetPath(Cache), true);
		if (Corrupt)
		{
			if (!FS.MakeDirectory(*Leaf, true))
				return false;
		}
		else if (!FFileHelper::SaveStringToFile(TEXT("fixture blocks extraction"), *Cache))
			return false;
	}
	auto R = C.Loader.LoadPackage(Src, C.Policy);
	T.TestTrue(*FString::Printf(TEXT("Specific rejection for %s: %s"), *Case, *R.Detail),
	           R.Error == Wanted->Key && R.Detail.Contains(Wanted->Value));
	T.TestFalse(TEXT("Unusable revision never entered mounted catalog"),
	            C.Loader.PinMountedPackage(TEXT("moda")).IsValid());
	if (Corrupt)
		FS.DeleteDirectory(*Leaf, false, false);
	if (Block)
		FS.Delete(*Cache);
	C.Policy.TrustedPackageSha256.AddUnique(Env(TEXT("UMF_TEST_CONTROL_SHA")));
	auto Control = C.Loader.LoadPackage(Env(TEXT("UMF_TEST_CONTROL")), C.Policy);
	return T.TestTrue(
	    *FString::Printf(TEXT("Original approved package still mounts after recovery: %s"), *Control.Detail),
	    Control.IsSuccess() && Control.Package.ModId == TEXT("moda"));
}
} // namespace Mod::Tests::Packages
