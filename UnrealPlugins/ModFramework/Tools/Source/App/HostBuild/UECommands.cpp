// Copyright (c) 2026 Nelaric Contributors
/** @file UECommands.cpp
 * @brief Adapts validated options to host build and metadata operations.
 */
#include "UECommands.h"

#include "App/CommandLineParser.h"
#include "Host/Files/Path.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/Unreal/MetadataBundle.h"
#include "HostBuild/Unreal/UEBuildAdapter.h"
#include "HostBuild/Unreal/UEHookBuild.h"
#include "HostBuild/Unreal/UEHostRules.h"
#include "HostBuild/Unreal/UEInvocation.h"
#include "HostBuild/Unreal/UEProjectBuild.h"
#include "Target/GameTarget.h"

#include <exception>
#include <iostream>
#include <string_view>

namespace Mod::BuildTool
{
using Tools::ParsedOptions;
namespace Options = Tools::Options;

namespace
{
UEHookTarget ReadTarget(const ParsedOptions& Arguments, std::string_view Configuration)
{
	UEHookTarget Target;
	Target.Engine = Arguments.Path(Options::Engine);
	Target.Project = Arguments.Path(Options::Project);
	Target.Target = Arguments.Text(Options::Target);
	Target.Platform = Arguments.Text(Options::Platform);
	Target.Configuration = Configuration;
	Target.Architecture = Tools::GameTarget::Architecture(Arguments.Text(Options::Architecture));
	return Target;
}

UEHookTarget ReadMetadataTarget(const ParsedOptions& Arguments)
{
	auto Target = ReadTarget(Arguments, Arguments.Text(Options::Configuration));
	Target.Metadata = Arguments.Path(Options::MetadataBundle);
	Target.SourceCommit = Arguments.Text(Options::SourceCommit);
	Target.EngineCommit = Arguments.Text(Options::EngineCommit);
	return Target;
}
} // namespace

int UECommands::WriteEditorBuildEvidence(const ParsedOptions& Arguments, void (*WriteEvidence)(const UEHookTarget&))
{
	UEHookTarget Target;
	Target.Engine = UEInvocation::EngineDirectory(Arguments.Path(Options::Engine));
	Target.Project = fs::canonical(Path::FileSystemPath(Arguments.Path(Options::Project)));
	Target.Target = Arguments.Text(Options::Target);
	Target.Platform = Arguments.Text(Options::Platform);
	Target.Configuration = Arguments.Text(Options::Configuration);
	try
	{
		WriteEvidence(Target);
	}
	catch (const std::exception& Error)
	{
		// An unsupported host cannot establish interactive metadata provenance.
		// Ordinary UBT builds remain available.
		std::cerr << "ModFramework Editor build evidence: " << Error.what() << '\n';
	}
	return 0;
}

int UECommands::StageHostSources(const ParsedOptions& Arguments)
{
	UEHostRules::StageSources(fs::canonical(Path::FileSystemPath(Arguments.Path(Options::Project))),
	                          Arguments.Text(Options::Target), Arguments.Text(Options::Platform),
	                          Arguments.Text(Options::Configuration));
	return 0;
}

int UECommands::BuildProject(const ParsedOptions& Arguments)
{
	UEProjectBuild::Build(ReadTarget(Arguments, Arguments.Text(Options::Configuration)));
	return 0;
}

int UECommands::BuildDevelopmentHost(const ParsedOptions& Arguments)
{
	UEHookTarget Target;
	Target.Engine = Arguments.Path(Options::Engine);
	Target.Project = Arguments.Path(Options::Project);
	const auto* SDK = Arguments.FindPath(Options::SDKPlugin);
	const auto Plugin = SDK ? fs::canonical(Path::FileSystemPath(*SDK)) : fs::path{};
	const auto Result = UEProjectBuild::BuildDevelopment(Target, Arguments.Path(Options::Workspace), Plugin);
	std::cout << Result.dump(2) << '\n';
	return std::cout ? 0 : 1;
}

int UECommands::PrepareMetadata(const ParsedOptions& Arguments)
{
	auto Target = ReadTarget(Arguments, "Development");
	Target.Mode = "bootstrap";
	Target.Metadata = Arguments.Path(Options::MetadataOutput);
	Target.SourceCommit = Arguments.Text(Options::SourceCommit);
	Target.EngineCommit = Arguments.Text(Options::EngineCommit);
	const auto SelectedPhase = Arguments.Text(Options::MetadataPhase);
	auto Phase = MetadataBundle::EPhase::Both;
	if (SelectedPhase == "bootstrap")
	{
		Phase = MetadataBundle::EPhase::Bootstrap;
	}
	else if (SelectedPhase == "export")
	{
		Phase = MetadataBundle::EPhase::Export;
	}
	MetadataBundle::Prepare(Target, Phase);
	return 0;
}

int UECommands::ProcessNativeBuildMetadata(const ParsedOptions& Arguments)
{
	const auto Request = ContextDocument::ReadJson(Arguments.Path(Options::Request));
	std::cout << MetadataBundle::ProcessNativeBuild(Request).dump(2) << '\n';
	return std::cout ? 0 : 1;
}

int UECommands::ValidateMetadata(const ParsedOptions& Arguments)
{
	MetadataBundle::Validate(ReadMetadataTarget(Arguments));
	return 0;
}

int UECommands::ImportMetadata(const ParsedOptions& Arguments)
{
	const auto Target = ReadMetadataTarget(Arguments);
	MetadataBundle::Consume(Target, UEHookBuild::MetadataInputs(Target));
	return 0;
}

int UECommands::RewriteNativeCompileActions(const ParsedOptions& Arguments)
{
	UEHookBuild::RewriteNativeCompileActions(Arguments.Path(Options::Actions));
	return 0;
}

int UECommands::BuildTarget(const ParsedOptions& Arguments)
{
	auto Target = ReadMetadataTarget(Arguments);
	Target.Mode = Arguments.Text(Options::BuildMode);
	UEHookBuild::Run(Target);
	return 0;
}

int UECommands::RefreshWatches(const ParsedOptions& Arguments)
{
	UEBuildAdapter::RefreshUEWatches(Arguments.Path(Options::Contexts));
	return 0;
}

int UECommands::FinalizeTarget(const ParsedOptions& Arguments)
{
	const auto Result =
	    UEBuildAdapter::FinalizeUETarget(Arguments.Path(Options::Contexts), Arguments.Path(Options::TargetReceipt));
	std::cout << Result.dump(2) << '\n';
	return std::cout ? 0 : 1;
}
} // namespace Mod::BuildTool
