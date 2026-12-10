// Copyright (c) 2026 Nelaric Contributors
#include "ArtifactEmitter.h"

#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Generation/Artifacts/ArtifactRenderer.h"
#include "Analysis/Declarations/Generation/Artifacts/GeneratedBatch.h"
#include "Analysis/Declarations/Generation/Artifacts/GenerationDestination.h"
#include "Analysis/Declarations/Generation/Artifacts/GenerationManifest.h"
#include "Analysis/Declarations/Generation/Artifacts/GenerationOutput.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <filesystem>
#include <iostream>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

void ArtifactEmitter::Emit(GenerationModel Model, const fs::path& OutputDirectory)
{
	auto Batch = ArtifactRenderer::RenderArtifacts(Model);
	const auto Manifest = GenerationManifest::MakeManifest(Model, Batch);
	const std::string ManifestName = Model.Input.ProjectName + ".generated-artifacts.json";
	const std::string ManifestBytes = Manifest.dump(2) + '\n';
	const auto Root = GenerationDestination::ResolveOutputRoot(Model, OutputDirectory);
	Batch.Files[ManifestName] = ManifestBytes;
	GenerationOutput::PublishGeneratedFiles(Root, Batch.Files, ManifestName);
	std::cout << Path::PathToUtf8(Root / ManifestName) << '\n';
}
} // namespace Mod::HeaderTool
