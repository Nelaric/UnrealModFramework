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
TArray<FAssetData> FindExportCandidates(IAssetRegistry& Registry, const TSet<FName>* SelectedPlugins);
FName ResolveExportOwner(const UBlueprint& Blueprint, FName ExplicitOwner, const TSet<FName>* SelectedPlugins);
} // namespace Mod::ExportCodeGenerator
