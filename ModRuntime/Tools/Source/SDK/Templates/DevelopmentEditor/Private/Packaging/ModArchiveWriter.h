// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.h */
#pragma once

#include "CoreMinimal.h"

class FArchive;
class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
/// Describes one cook platform and native library variant in a package.
struct FModCookTarget
{
	const TCHAR* Platform;
	const TCHAR* Architecture;
	const TCHAR* CookPlatform;
	const TCHAR* NativeSuffix;
};

/// Borrows the static catalog of supported package targets.
TArrayView<const FModCookTarget> GetModCookTargets();

FString PackageJson(const TSharedRef<FJsonObject>& Object);
FString PackageFileDigest(const FString& Filename);
bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles);
FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files);

/// Writes an owned partial package and publishes it at commit.
class FModArchiveWriter
{
public:
	FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory);
	~FModArchiveWriter();

	/// Opens the partial archive and writes the versioned manifest.
	bool Begin(const TSharedRef<FJsonObject>& Manifest, FString& OutError);
	/// Adds the verified payload for this target to the partial archive.
	bool AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release, const FString& Stage,
	               const FString& ProjectName, const FString& NativeLibrary, FString& OutError);
	/// Finishes the archive and publishes the result at the requested path.
	bool Commit(TSharedRef<FJsonObject> Result, FString& OutError);

private:
	FString Destination;
	FString Partial;
	FString ManifestDigest;
	TUniquePtr<FArchive> Writer;
	TArray<TSharedPtr<FJsonValue>> Groups;
	int64 ManifestSize = 0;
	int32 EntryCount = 0;
	bool bOwnsPartial = false;
};
} // namespace Mod::Editor
