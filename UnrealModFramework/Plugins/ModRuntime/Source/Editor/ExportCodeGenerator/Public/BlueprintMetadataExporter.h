// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintMetadataExporter.h */
#pragma once

#include "Containers/UnrealString.h"

namespace Mod::ExportCodeGenerator
{
/// Exports saved Blueprint declarations in the Editor and in automation.
class FBlueprintMetadataExporter
{
public:
	/// Writes a deterministic Blueprint snapshot on the game thread.
	static EXPORTCODEGENERATOR_API bool Export(const FString& Output, const FString& ScopePath, FString& OutError);
};
} // namespace Mod::ExportCodeGenerator
