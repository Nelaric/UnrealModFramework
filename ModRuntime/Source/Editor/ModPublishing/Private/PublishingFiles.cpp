// Copyright (c) 2026 Nelaric Contributors
/** @file PublishingFiles.cpp
 * @brief Uses physical project files so a commandlet can work on another author project without opening it.
 */
#include "PublishingFiles.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

#include <filesystem>

namespace Mod::Publishing::Files
{
FString EditorPath(const FString& Path)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), Path);
}

bool ResolveProject(const FString& Input, FString& ProjectFile, FString& Error)
{
	ProjectFile = Input.IsEmpty() ? FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath())
	                              : EditorPath(Input);
	if (!FPaths::GetExtension(ProjectFile).Equals(TEXT("uproject"), ESearchCase::IgnoreCase) ||
	    !FPaths::FileExists(ProjectFile))
	{
		Error = TEXT("Author project not found: ") + ProjectFile;
		return false;
	}
	return true;
}

bool ReadObject(const FString& Path, TSharedPtr<FJsonObject>& Object, FString& Error)
{
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	if (Size <= 0 || Size > 64 * 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *Path) ||
	    !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) || !Object.IsValid())
	{
		Error = TEXT("Cannot read a JSON object from ") + Path;
		return false;
	}
	return true;
}

bool Rename(const FString& From, const FString& To, FString& Error)
{
	// A native rename also supports directories and avoids deleting an existing file before the replacement is ready.
	std::error_code Status;
#if PLATFORM_WINDOWS
	std::filesystem::rename(*From, *To, Status);
#else
	std::filesystem::rename(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To), Status);
#endif
	if (Status)
	{
		Error = FString::Printf(TEXT("Cannot rename %s to %s (OS error %d)."), *From, *To, Status.value());
		return false;
	}
	return true;
}

bool WriteText(const FString& Path, const FString& Text, FString& Error)
{
	const FString Destination = FPaths::ConvertRelativePathToFull(Path);
	if (!FPaths::GetExtension(Destination).Equals(TEXT("json"), ESearchCase::IgnoreCase) ||
	    !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Destination), true))
	{
		Error = TEXT("Invalid JSON output path: ") + Destination;
		return false;
	}
	const FString Temp = Destination + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Error = TEXT("Cannot write ") + Temp;
	}
	else if (Rename(Temp, Destination, Error))
	{
		return true;
	}
	IFileManager::Get().Delete(*Temp, false, false, true);
	return false;
}
} // namespace Mod::Publishing::Files
