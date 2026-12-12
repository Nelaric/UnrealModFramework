// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialTemplate.cpp
 * @brief Compares shader graphs before emitting host program imports.
 */
#include "ModMaterialTemplate.h"

#include "Material/ModMaterialProgram.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace MaterialGraph
{
using namespace ModContent;

constexpr int32 MaxGraphBytes = 32 * 1024 * 1024;
constexpr int32 MaxExpressions = 32768;

/// Bounded archive for comparing two authoring graphs in the same engine.
class FGraphWriter final : public FMemoryWriter
{
public:
	explicit FGraphWriter(TArray<uint8>& Out) : FMemoryWriter(Out, true)
	{
		ArNoDelta = true;
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (IsError() || Count < 0 || Tell() < 0 || Tell() > MaxGraphBytes - Count)
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Count);
	}
};

/** @brief Encodes expression references as ordered node indices.
 * @details External function, texture and parameter collection bindings
 * keep their object paths. The local slot number replaces the Mod path.
 */
class FGraphArchive final : public FObjectAndNameAsStringProxyArchive
{
public:
	explicit FGraphArchive(FArchive& Bytes) : FObjectAndNameAsStringProxyArchive(Bytes, false)
	{
	}

	bool Record(UMaterialInterface& Material)
	{
		if (!Material.IsEditorOnlyDataValid())
		{
			return false;
		}
		TArray<UObject*> Nodes{&Material, Material.GetEditorOnlyData()};
		if (UMaterial* Base = Cast<UMaterial>(&Material))
		{
			if (Base->GetExpressions().Num() > MaxExpressions)
			{
				return false;
			}
			for (UMaterialExpression* Expression : Base->GetExpressions())
			{
				Nodes.Add(Expression);
			}
		}
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			if (!IsValid(Nodes[Index]) || Ids.Contains(Nodes[Index]))
			{
				return false;
			}
			Ids.Add(Nodes[Index], Index);
		}

		// No platform shader generator is invoked here. Comparing every
		// input preserves switches that are inactive in the author's RHI.
		int32 Count = Nodes.Num();
		InnerArchive << Count;
		for (UObject* Node : Nodes)
		{
			UClass* Type = Node->GetClass();
			FString ClassPath = Type->GetPathName();
			InnerArchive << ClassPath;
			Type->SerializeTaggedProperties(*this, reinterpret_cast<uint8*>(Node), Type, nullptr);
			if (IsError() || InnerArchive.IsError())
			{
				return false;
			}
		}
		return true;
	}

	bool ShouldSkipProperty(const FProperty* Property) const override
	{
		const FName Field = Property->GetFName();
		// Duplicating a material may renew these revision markers. The
		// expression inputs themselves are compared, including defaults.
		if ((Field == TEXT("StateId") && Property->GetOwnerClass() == UMaterial::StaticClass()) ||
		    (Field == TEXT("ParameterStateId") &&
		     Property->GetOwnerClass() == UMaterialInstanceConstant::StaticClass()) ||
		    (Field == TEXT("bIncludedInBaseGame") && Property->GetOwnerClass() == UMaterialInterface::StaticClass()))
		{
			return true;
		}
		if (Property->GetOwnerClass() == UMaterialExpression::StaticClass() &&
		    (Field == TEXT("MaterialExpressionEditorX") || Field == TEXT("MaterialExpressionEditorY") ||
		     Field == TEXT("MaterialExpressionGuid")))
		{
			return true;
		}
		// A constant instance owns these uniform values. They never
		// select a permutation, even when it overrides static inputs too.
		if (Property->GetOwnerClass() == UMaterialInstance::StaticClass() &&
		    (Field == TEXT("ScalarParameterValues") || Field == TEXT("VectorParameterValues") ||
		     Field == TEXT("DoubleVectorParameterValues")))
		{
			return true;
		}
		return FObjectAndNameAsStringProxyArchive::ShouldSkipProperty(Property);
	}

	using FObjectAndNameAsStringProxyArchive::operator<<;

	FArchive& operator<<(UObject*& Value) override
	{
		const int32* Id = Ids.Find(Value);
		int32 Index = Id ? *Id : INDEX_NONE;
		InnerArchive << Index;
		if (!Id)
		{
			FString Path = Value ? Value->GetPathName() : FString();
			InnerArchive << Path;
		}
		return *this;
	}

	FArchive& operator<<(FObjectPtr& Value) override
	{
		UObject* Object = Value.Get();
		return *this << Object;
	}

private:
	TMap<const UObject*, int32> Ids;
};

bool EncodeGraph(UMaterialInterface& Material, TArray<uint8>& Graph)
{
	FGraphWriter Bytes(Graph);
	FGraphArchive Archive(Bytes);
	return Archive.Record(Material);
}

TArray<UMaterialInterface*> TemplateCandidates(UMaterialInterface& Source)
{
	TArray<UMaterialInterface*> Candidates;
	// Asset registry enumeration also covers matching engine assets
	// that have not yet been loaded in a headless authoring commandlet.
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.ClassPaths.Add(Source.GetClass()->GetClassPathName());
	Filter.PackagePaths.Add(TEXT("/Engine"));
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetName == Source.GetFName() && !Asset.PackageName.ToString().StartsWith(TEXT("/Engine/Editor")))
		{
			Asset.GetAsset();
		}
	}

	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		if (It->GetClass() != Source.GetClass() || !MaterialIR::IsTemplate(**It) || !It->IsEditorOnlyDataValid())
		{
			continue;
		}
		if (const UMaterial* Base = Cast<UMaterial>(&Source))
		{
			const auto* Other = static_cast<const UMaterial*>(*It);
			if (Base->MaterialDomain != Other->MaterialDomain ||
			    Base->GetExpressions().Num() != Other->GetExpressions().Num())
			{
				continue;
			}
		}
		else if (static_cast<UMaterialInstance&>(Source).Parent != static_cast<UMaterialInstance*>(*It)->Parent)
		{
			continue;
		}
		Candidates.Add(*It);
	}
	Candidates.Sort([](const UMaterialInterface& A, const UMaterialInterface& B)
	                { return A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0; });
	return Candidates;
}

bool MatchesProgram(UMaterialInterface& Source, const TArray<uint8>& Graph, UMaterialInterface& Candidate)
{
	const auto SourceTextures = Source.GetReferencedTextures();
	const auto CandidateTextures = Candidate.GetReferencedTextures();
	if (SourceTextures.Num() != CandidateTextures.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < SourceTextures.Num(); ++Index)
	{
		if (SourceTextures[Index] != CandidateTextures[Index])
		{
			return false;
		}
	}
	TArray<uint8> CandidateGraph;
	return EncodeGraph(Candidate, CandidateGraph) && Graph == CandidateGraph;
}
} // namespace MaterialGraph

bool ResolveMaterialTemplate(UMaterialInterface& Material, ModContent::FResourceSlot& Slot, FString& Error)
{
	using namespace MaterialGraph;
	TArray<uint8> Graph;
	if (!EncodeGraph(Material, Graph))
	{
		Error = TEXT("Cannot capture material expressions and bindings for ") + Material.GetPathName();
		return false;
	}
	for (UMaterialInterface* Candidate : TemplateCandidates(Material))
	{
		if (!MatchesProgram(Material, Graph, *Candidate))
		{
			continue;
		}
		FResourceSlot Result;
		Result.Kind = TEXT("Material");
		Result.Version = MaterialIR::ProgramVersion;
		if (MaterialIR::EncodeProgram(*Candidate, Result.Input))
		{
			Slot = MoveTemp(Result);
			return true;
		}
	}
	Error = TEXT("No equivalent host shader program for ") + Material.GetPathName() +
	        TEXT(". This graph or static permutation needs new platform shaders.");
	return false;
}
} // namespace Mod::Editor
