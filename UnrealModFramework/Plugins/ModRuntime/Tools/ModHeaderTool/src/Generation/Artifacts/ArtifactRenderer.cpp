// Copyright (c) 2026 Nelaric Contributors
#include "ArtifactRenderer.h"

#include "ModHeaderTool/src/Generation/Abi/NativeABIGenerator.h"
#include "ModHeaderTool/src/Files/TextFile.h"
#include "ModHeaderTool/src/Generation/Artifacts/GeneratedSource.h"
#include "ModHeaderTool/src/Generation/Artifacts/ExtensionWriter.h"
#include "ModHeaderTool/src/Generation/Artifacts/HostBridgeWriter.h"
#include "ModHeaderTool/src/Generation/Artifacts/LifecycleExport.h"
#include "ModHeaderTool/src/Generation/Artifacts/Projection.h"
#include "ModHeaderTool/src/Generation/Artifacts/ProjectionWriter.h"
#include "ModHeaderTool/src/Generation/Artifacts/SdkViewWriter.h"
#include "ModHeaderTool/src/Generation/GenerationInput.h"

#include <utility>

namespace Mod::HeaderTool
{
GeneratedBatch ArtifactRenderer::RenderArtifacts(GenerationModel& Model)
{
	auto Projection = ProjectionWriter::BuildProjection(Model);
	GeneratedBatch Batch;
	if (!Model.bSdkContract)
	{
		SdkViewWriter::WriteSdk(Model, Batch.Files);
		HostBridgeWriter::WriteHost(Model, Projection.ContractHash, Batch.Files);
	}
	WriteExtensions(Model, Batch.Files);
	Batch.NativeABI =
	    NativeABIGenerator::WriteNativeABI(Model, Batch.Files, Projection.ContractHash, Projection.ProjectionHash,
	                                       Projection.Lifecycle, Projection.ErrorHeader);
	const auto ContractPath = "Contract/" + Model.Input.ProjectName + ".sdkcontract.json";
	if (Projection.Contract.contains("extensions") || !Projection.Lifecycle.is_null())
	{
		auto Sdk = Json::parse(Batch.Files.at(ContractPath));
		if (Projection.Contract.contains("extensions"))
		{
			Sdk["extensions"] = Projection.Contract.at("extensions");
		}
		for (auto& Type : Sdk.at("types"))
		{
			for (const auto& Description : Projection.Contract.at("types"))
			{
				if (!Projection.Lifecycle.is_null() && Description.at("typeId") == Type.at("id") &&
				    Description.at("scope") == "World")
				{
					Type["serviceSignature"] = Description.at("callingTableHash");
					break;
				}
			}
		}
		Batch.Files[ContractPath] = Sdk.dump(2) + '\n';
	}
	for (auto& [Path, Text] : Batch.Files)
	{
		if (Path.ends_with(".h") || Path.ends_with(".cpp"))
		{
			Text = GeneratedSource::SourceBytes(Text);
		}
	}
	Batch.Files.merge(Model.HookSources);
	if (!Projection.Lifecycle.is_null())
	{
		Batch.Files["SDK/Public/ModExtensionABI.h"] =
		    TextFile::ReadTextFile(Model.LifecycleSource / "ModExtensionABI.h");
		Batch.Files[LifecycleExport::LifecyclePath] = std::move(Projection.LifecycleExport);
	}
	Batch.Files["Contract/" + Model.Input.ProjectName + ".modcontract.json"] = Projection.Contract.dump(2) + '\n';
	Batch.Files["Diagnostics/" + Model.Input.ProjectName + ".sources.json"] = Projection.Sources.dump(2) + '\n';
	Batch.ErrorHeader = std::move(Projection.ErrorHeader);
	Batch.ContractHash = std::move(Projection.ContractHash);
	Batch.ProjectionHash = std::move(Projection.ProjectionHash);
	return Batch;
}
} // namespace Mod::HeaderTool
