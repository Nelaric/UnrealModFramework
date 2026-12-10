// Copyright (c) 2026 Nelaric Contributors
#include "HostBuild.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/TemporaryName.h"
#include "Common/Hash/Hash.h"
#include "HostBuild/ArchiveBuild/ArchiveWitness.h"
#include "HostBuild/ArchiveBuild/BuildInputs.h"
#include "HostBuild/ArchiveBuild/CompilerDependencies.h"
#include "HostBuild/ArchiveBuild/HostCompiler.h"
#include "HostBuild/ArchiveBuild/HostPlan.h"
#include "HostBuild/ArchiveBuild/HostPublisher.h"
#include "HostBuild/ArchiveBuild/LinkReceiptVerifier.h"
#include "HostBuild/ArchiveBuild/OwnedStage.h"
#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

HostBuild::HostBuild(fs::path ContextFile, fs::path ManifestFile)
    : Context(std::move(ContextFile)), Manifest(std::move(ManifestFile))
{
}

Json HostBuild::Plan() const
{
	return HostPlan::MakePlan(BuildInputs::ReadRequest(Context, Manifest));
}

Json HostBuild::Build(std::string_view ExpectedInput) const
{
	const BuildLock Generation(fs::canonical(Manifest).parent_path() / ".mht.lock", "");
	Request BuildRequest = BuildInputs::ReadRequest(Context, Manifest);
	BuildLock Lock(BuildRequest.Library);
	const Json Plan = HostPlan::MakePlan(BuildRequest);
	if (!ExpectedInput.empty() && ExpectedInput != Plan.at("inputFingerprint").get<std::string>())
	{
		throw std::runtime_error("InputsChanged: this MBT action no longer matches its planned input fingerprint.");
	}
	if (Plan.at("upToDate").get<bool>())
	{
		Json Result = Plan;
		Result["status"] = "UpToDate";
		return Result;
	}
	const fs::path Work = BuildRequest.Library.parent_path() / (".mbt-stage-" + TemporaryName::UniqueSuffix());
	if (!fs::create_directory(Work))
	{
		throw std::runtime_error("Cannot create a fresh owned build stage.");
	}
	OwnedStage Stage{Work, BuildRequest.Library.parent_path()};
	const std::string LinkWitness =
	    BuildRequest.bPeLinkWitness
	        ? std::string(ArchiveWitness::LinkWitnessPrefix) +
	              Hash::HashBytes(BuildRequest.ContextHash + BuildRequest.GenerationId + TemporaryName::UniqueSuffix())
	        : std::string();
	const auto Started = fs::file_time_type::clock::now();
	const auto Archive = HostCompiler::CompileArchive(BuildRequest, Work, LinkWitness, Started);
	const auto Dependencies = CompilerDependencies::HashCompilerDependencies(Archive.Dependencies, Started);
	const Request Current = BuildInputs::ReadRequest(Context, Manifest);
	if (Current.Inputs != BuildRequest.Inputs)
	{
		throw std::runtime_error("InputsChanged: build inputs changed before publication.");
	}
	for (const auto& [Path, Digest] : Dependencies)
	{
		BuildRequest.Inputs[Path] = Digest;
	}
	HostPublisher::PublishHostArchive(BuildRequest, Archive.Path, LinkWitness, Dependencies);
	Json Result = HostPlan::MakePlan(BuildRequest);
	if (!Result.at("upToDate").get<bool>())
	{
		throw std::runtime_error("Published archive failed receipt verification.");
	}
	Result["status"] = "Built";
	return Result;
}

Json HostBuild::Finalize(const fs::path& LinkReceipt) const
{
	const BuildLock Generation(fs::canonical(Manifest).parent_path() / ".mht.lock", "");
	const Request Request = BuildInputs::ReadRequest(Context, Manifest);
	const BuildLock Library(Request.Library);
	const Json Plan = HostPlan::CurrentHostPlan(Request);
	const fs::path LinkPath = fs::canonical(LinkReceipt);
	const std::string Bytes = File::ReadFile(LinkPath);
	const std::string LinkHash = Hash::HashBytes(Bytes);
	return LinkReceiptVerifier::VerifyLink(Request, Plan, LinkPath, Json::parse(Bytes), LinkHash);
}

} // namespace Mod::BuildTool
