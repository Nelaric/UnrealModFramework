// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "UObject/NameTypes.h"

class IAssetRegistry;
class UBlueprint;

namespace Mod::ExportCodeGenerator
{
TArray<FString> GetExportContentRoots();
TArray<FAssetData> FindExportCandidates(IAssetRegistry& Registry, const TArray<FString>& Roots, bool bRescan);
FName ResolveExportOwner(const UBlueprint& Blueprint, FName ExplicitOwner);
} // namespace Mod::ExportCodeGenerator
