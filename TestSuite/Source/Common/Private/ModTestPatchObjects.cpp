// Copyright (c) 2026 Nelaric Contributors
#include "ModTestPatchObjects.h"
#include "Components/SceneComponent.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
namespace
{
void TracePatch(const TCHAR* Event, const AActor& Actor)
{
	const auto File = FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_PATCH_TRACE"));
	if (!File.IsEmpty())
		FFileHelper::SaveStringToFile(FString(Event) + TEXT(" ") + Actor.GetPathName() + TEXT("\n"), *File,
		                              FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
		                              FILEWRITE_Append);
}
} // namespace
AModTestPatchActor::AModTestPatchActor()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}
void AModTestPatchActor::PostActorCreated()
{
	Super::PostActorCreated();
	TracePatch(TEXT("spawn"), *this);
}
void AModTestPatchActor::Destroyed()
{
	TracePatch(TEXT("destroy"), *this);
	Super::Destroyed();
}
