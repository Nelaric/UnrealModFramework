// Copyright (c) 2026 Nelaric Contributors
#include "UECommands.h"

#include "Common/Files/Path.h"
#include "Common/Process/ProcessEnvironment.h"
#include "ModBuildTool/src/Build/ContextDocument.h"
#include "ModBuildTool/src/Build/Unreal/EditorBuildState.h"
#include "ModBuildTool/src/Build/Unreal/EditorSDKTask.h"
#include "ModBuildTool/src/Build/Unreal/MetadataBundle.h"
#include "ModBuildTool/src/Build/Unreal/UEBuildAdapter.h"
#include "ModBuildTool/src/Build/Unreal/UEHookBuild.h"
#include "ModBuildTool/src/Build/Unreal/UEHostRules.h"
#include "ModBuildTool/src/Build/Unreal/UEInvocation.h"
#include "ModBuildTool/src/Build/Unreal/UEProjectBuild.h"

#include <iostream>
#include <stdexcept>

namespace Mod::BuildTool
{
namespace
{
UEHookTarget ReadTarget(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	auto Target = UEHookTarget{.Engine = Path::PathFromUtf8(Options.at("--engine")),
	                           .Project = Path::PathFromUtf8(Options.at("--project")),
	                           .Target = Options.at("--target"),
	                           .Platform = Options.at("--platform"),
	                           .Configuration = "Development",
	                           .Architecture = Options.at("--architecture"),
	                           .Mode = {},
	                           .Metadata = {},
	                           .SourceCommit = {},
	                           .EngineCommit = {}};
	for (const auto* Name : {&Target.Target, &Target.Platform, &Target.Architecture})
	{
		if (Name->empty() ||
		    Name->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != Name->npos)
		{
			throw std::runtime_error("Invalid Unreal target identifier.");
		}
	}
	return Target;
}

} // namespace

int UECommands::EditorBuildWitness(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	const UEHookTarget Target{.Engine = UEInvocation::EngineDirectory(Path::PathFromUtf8(Options.at("--engine"))),
	                          .Project =
	                              fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Options.at("--project")))),
	                          .Target = Options.at("--target"),
	                          .Platform = Options.at("--platform"),
	                          .Configuration = Options.at("--configuration"),
	                          .Architecture = {},
	                          .Mode = {},
	                          .Metadata = {},
	                          .SourceCommit = {},
	                          .EngineCommit = {}};
	try
	{
		if (Command.Name == "capture-editor-inputs")
		{
			EditorBuildState::Capture(Target);
		}
		else
		{
			EditorBuildState::Record(Target);
		}
	}
	catch (const std::exception& Error)
	{
		// An unsupported host cannot establish interactive metadata provenance.
		// Ordinary UBT builds remain available.
		std::cerr << "ModRuntime Editor build evidence: " << Error.what() << '\n';
	}
	return 0;
}

int UECommands::RunEditorSDKTask(const CommandArguments& Command)
{
	const auto Task = Path::PathFromUtf8(Command.Options.at("--task"));
	if (Command.Name == "validate-editor-sdk-inputs")
	{
		EditorSDKTask::ValidatePublishInputs(Task);
	}
	else
	{
		EditorSDKTask::Run(Task);
	}
	return 0;
}

int UECommands::GuardHost(const CommandArguments& Command)
{
	UEHostRules::Guard(fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Command.Options.at("--project")))));
	return 0;
}

int UECommands::StageHostSources(const CommandArguments& Command)
{
	UEHostRules::StageSources(fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Command.Options.at("--project")))),
	                          Command.Options.at("--target"), Command.Options.at("--platform"),
	                          Command.Options.at("--configuration"));
	return 0;
}

int UECommands::BuildProject(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	UEProjectBuild::Build(std::move(Target));
	return 0;
}

int UECommands::BuildDevelopmentHost(const CommandArguments& Command)
{
	UEHookTarget Target;
	Target.Engine = Path::PathFromUtf8(Command.Options.at("--engine"));
	Target.Project = Path::PathFromUtf8(Command.Options.at("--project"));
	const auto SDK = Command.Options.find("--sdk-plugin");
	const auto Plugin = SDK == Command.Options.end()
	                        ? fs::path{}
	                        : fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(SDK->second)));
	const auto Result =
	    UEProjectBuild::BuildDevelopment(Target, Path::PathFromUtf8(Command.Options.at("--workspace")), Plugin);
	std::cout << Result.dump(2) << '\n';
	return std::cout ? 0 : 1;
}

int UECommands::PrepareAuthorContracts(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	const auto Profiles = EditorSDKTask::PrepareAuthorContracts(Path::PathFromUtf8(Options.at("--project")),
	                                                            Path::PathFromUtf8(Options.at("--engine")));
	std::cout << Profiles.dump(2) << '\n';
	return std::cout ? 0 : 1;
}

int UECommands::PrepareMetadata(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Mode = "bootstrap";
	Target.Metadata = Path::PathFromUtf8(Command.Options.at("--output"));
	Target.SourceCommit = Command.Options.at("--commit");
	Target.EngineCommit = Command.Options.at("--engine-commit");
	const auto Phase = Command.Name == "prepare-editor-bootstrap" ? MetadataBundle::EPhase::Bootstrap
	                   : Command.Name == "export-metadata"        ? MetadataBundle::EPhase::Export
	                                                              : MetadataBundle::EPhase::Both;
	if (Phase != MetadataBundle::EPhase::Both)
	{
		Target.Configuration = Command.Options.at("--configuration");
	}
	MetadataBundle::Prepare(Target, Phase);
	return 0;
}

int UECommands::ProcessNativeBuildMetadata(const CommandArguments& Command)
{
	std::cout << MetadataBundle::ProcessNativeBuild(
	                 ContextDocument::ReadJson(Path::PathFromUtf8(Command.Options.at("--request"))))
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}

int UECommands::ValidateMetadata(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	Target.Metadata = Path::PathFromUtf8(Command.Options.at("--metadata"));
	Target.SourceCommit = Command.Options.at("--commit");
	Target.EngineCommit = Command.Options.at("--engine-commit");
	if (Command.Name == "import-ue-metadata")
	{
		MetadataBundle::Consume(Target, UEHookBuild::MetadataInputs(Target));
	}
	else
	{
		MetadataBundle::Validate(Target);
	}
	return 0;
}

int UECommands::ExportUEActions(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	const auto Phase = Command.Options.at("--phase");
	if (Phase != "prepare" && Phase != "resume")
	{
		throw std::runtime_error("export-ue-actions requires --phase prepare or resume.");
	}
	UEHookBuild::ExportGameActions(Target, Path::PathFromUtf8(Command.Options.at("--actions")), Phase == "prepare");
	return 0;
}

int UECommands::ExecuteUEActions(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	UEHookBuild::ExecuteGameActions(Target, Path::PathFromUtf8(Command.Options.at("--actions")));
	return 0;
}

int UECommands::RewriteNativeCompileActions(const CommandArguments& Command)
{
	UEHookBuild::RewriteNativeCompileActions(Path::PathFromUtf8(Command.Options.at("--actions")));
	return 0;
}

int UECommands::BuildTarget(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Mode = Command.Options.at("--mode");
	if (Target.Mode != "normal" && Target.Mode != "rebuild")
	{
		throw std::runtime_error(
		    "build-ue-target mode must be normal or rebuild. Use prepare-metadata for Editor bootstrap.");
	}
	Target.Configuration = Command.Options.at("--configuration");
	Target.Metadata = Path::PathFromUtf8(Command.Options.at("--metadata"));
	Target.SourceCommit = Command.Options.at("--commit");
	Target.EngineCommit = Command.Options.at("--engine-commit");
	UEHookBuild::Run(Target);
	return 0;
}

int UECommands::RefreshWatches(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	UEBuildAdapter::RefreshUEWatches(Path::PathFromUtf8(Options.at("--contexts")));
	return 0;
}

int UECommands::FinalizeTarget(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	std::cout << UEBuildAdapter::FinalizeUETarget(Path::PathFromUtf8(Options.at("--contexts")),
	                                              Path::PathFromUtf8(Options.at("--ue-target-receipt")))
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}
} // namespace Mod::BuildTool
