// Copyright (c) 2026 Nelaric Contributors
/** @file PublishingFiles.h
 * @brief Project paths and local JSON persistence shared by publishing and
 * SDK operations.
 */
#pragma once

#include "JsonObjectConverter.h"
#include "Misc/Paths.h"

/** @brief Filesystem operations for the running Editor and explicitly
 * selected standalone author projects.
 */
namespace Mod::Publishing::Files
{
/** @brief Anchors Editor and commandlet inputs at the running project.
 * @post The returned path is absolute even when UE stores the project
 * directory relative to the executable.
 * @param Path Filesystem path of the requested file or directory.
 */
FString EditorPath(const FString& Path);

/** @brief Resolves an optional .uproject to an absolute path, defaulting to
 * the running project.
 * @validation Requires an existing project file. Relative input starts at
 * the running project.
 * @failure Returns false and sets Error.
 * @param Error Diagnostic populated when the operation fails.
 * @param Input Supplied path or serialized input.
 * @param ProjectFile Author project descriptor path.
 * @return True if the project descriptor could be resolved.
 */
bool ResolveProject(const FString& Input, FString& ProjectFile, FString& Error);

/** @brief Reads a local JSON object.
 * @validation Rejects empty, oversized or invalid documents.
 * @failure Returns false and sets Error with the failing path.
 * @param Error Diagnostic populated when the operation fails.
 * @param Object JSON object for this operation.
 * @param Path Filesystem path of the requested file or directory.
 * @return True when the document contains a valid JSON object.
 */
bool ReadObject(const FString& Path, TSharedPtr<FJsonObject>& Object, FString& Error);

/** @brief Decodes a reflected record from a local JSON object.
 * @validation Checks reflected types. The caller validates domain
 * requirements before acting on the record.
 * @failure Returns false with Error, leaving the destination unchanged.
 * @param Error Diagnostic populated when the operation fails.
 * @param Path Filesystem path of the requested file or directory.
 * @param Record Typed document being transferred.
 * @return True when the typed record was decoded.
 * @tparam T Reflected record type for JSON serialization.
 */
template <typename T> bool Read(const FString& Path, T& Record, FString& Error)
{
	TSharedPtr<FJsonObject> Object;
	if (!ReadObject(Path, Object, Error))
	{
		return false;
	}
	T Parsed;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), &Parsed, 0, CPF_Transient))
	{
		Error = TEXT("Invalid record in ") + Path;
		return false;
	}
	Record = MoveTemp(Parsed);
	return true;
}

/** @brief Renames a staged file or directory on the same filesystem.
 * @pre Both paths are absolute. The caller owns the source and authorizes
 * replacement of the destination.
 * @failure Returns false with Error if the native rename fails.
 * @param Error Diagnostic populated when the operation fails.
 * @param From Original filesystem location.
 * @param To New filesystem location.
 * @return True if the destination replaced the source path.
 */
bool Rename(const FString& From, const FString& To, FString& Error);

/** @brief Commits UTF-8 JSON by replacing a sibling temporary file in one
 * rename.
 * @validation Checks the JSON extension, output directory and write result.
 * @failure Returns false with Error without truncating an existing
 * destination.
 * @param Error Diagnostic populated when the operation fails.
 * @param Path Filesystem path of the requested file or directory.
 * @param Text UTF-8 document text.
 * @return True after publishing the text file.
 */
bool WriteText(const FString& Path, const FString& Text, FString& Error);

/** @brief Serializes a reflected record, excluding transient fields.
 * @validation Checks serialization and delegates atomic replacement to
 * WriteText.
 * @failure Returns false with Error without changing an existing record.
 * @param Error Diagnostic populated when the operation fails.
 * @param Path Filesystem path of the requested file or directory.
 * @param Record Typed document being transferred.
 * @return True after publishing the serialized record.
 * @tparam T Reflected record type for JSON serialization.
 */
template <typename T> bool Write(const FString& Path, const T& Record, FString& Error)
{
	FString Text;
	if (!FJsonObjectConverter::UStructToJsonObjectString(Record, Text, 0, CPF_Transient))
	{
		Error = TEXT("Cannot serialize ") + Path;
		return false;
	}
	return WriteText(Path, Text, Error);
}
} // namespace Mod::Publishing::Files
