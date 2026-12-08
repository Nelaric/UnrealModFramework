// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "CoreMinimal.h"

class FArchive;
class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
struct FModCookTarget
{
	const TCHAR* Platform;
	const TCHAR* Architecture;
	const TCHAR* CookPlatform;
	const TCHAR* NativeSuffix;
};

TArrayView<const FModCookTarget> GetModCookTargets();

FString PackageJson(const TSharedRef<FJsonObject>& Object);
FString PackageFileDigest(const FString& Filename);
bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles);
FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files);

class FModArchiveWriter
{
public:
	FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory);
	~FModArchiveWriter();

	bool Begin(const TSharedRef<FJsonObject>& Manifest, FString& OutError);
	bool AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release, const FString& Stage,
	               const FString& ProjectName, const FString& NativeLibrary, FString& OutError);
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
