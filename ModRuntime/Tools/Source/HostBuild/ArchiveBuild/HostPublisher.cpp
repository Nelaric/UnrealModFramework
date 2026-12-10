// Copyright (c) 2026 Nelaric Contributors
#include "HostPublisher.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "HostBuild/ArchiveBuild/BuildInputs.h"
#include "App/HostBuild/Version.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

void HostPublisher::PublishHostArchive(const Request& Request, const fs::path& Archive, const std::string& LinkWitness,
                                       const std::map<fs::path, std::string>& Dependencies)
{
	const Json Receipt = {{"format", "UMF.ModHostReceipt"},
	                      {"schemaVersion", 2},
	                      {"toolVersion", Version::ToolVersion},
	                      {"ownerModule", Request.Owner},
	                      {"target", Request.Context.at("target")},
	                      {"contextHash", Request.ContextHash},
	                      {"generationId", Request.GenerationId},
	                      {"inputFingerprint", BuildInputs::Fingerprint(Request.Inputs)},
	                      {"environmentHash", Request.EnvironmentHash},
	                      {"library", Path::PathToUtf8(Request.Library)},
	                      {"libraryHash", Hash::HashFile(Archive)},
	                      {"linkWitness", LinkWitness},
	                      {"registrationAnchor", Request.Anchor},
	                      {"requiredSymbols", Request.RequiredSymbols},
	                      {"publicArtifacts", Request.PublicArtifacts},
	                      {"owningBinary", Request.OwningBinary},
	                      {"contractHash", Request.Manifest.at("contractHash")},
	                      {"projectionHash", Request.Manifest.at("projectionHash")},
	                      {"nativeABIHash", Request.NativeABIHash},
	                      {"compilerDependencies", BuildInputs::InputList(Dependencies)}};
	// INVARIANT: Publish the receipt last. Its archive hash prevents reuse
	// if publication changed the archive before updating the receipt.
	File::ReplaceFileAtomically(Archive, Request.Library);
	File::WriteFileAtomically(Request.Receipt, Receipt.dump(2) + "\n");
}
} // namespace Mod::BuildTool
