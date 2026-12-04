// Copyright (c) 2026 Nelaric Contributors
#include "UeCommands.h"

#include "Common/Files/Path.h"
#include "Common/Process/ProcessEnvironment.h"
#include "ModBuildTool/src/Build/ContextDocument.h"
#include "ModBuildTool/src/Build/Unreal/EditorBuildState.h"
#include "ModBuildTool/src/Build/Unreal/EditorSdkTask.h"
#include "ModBuildTool/src/Build/Unreal/MetadataBundle.h"
#include "ModBuildTool/src/Build/Unreal/UeBuildAdapter.h"
#include "ModBuildTool/src/Build/Unreal/UeHookBuild.h"
#include "ModBuildTool/src/Build/Unreal/UeHostRules.h"
#include "ModBuildTool/src/Build/Unreal/UeInvocation.h"
#include "ModBuildTool/src/Build/Unreal/UeProjectBuild.h"

#include <iostream>
#include <stdexcept>

namespace Mod::BuildTool
{
namespace
{
UeHookTarget ReadTarget(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	auto Target = UeHookTarget{.Engine = Path::PathFromUtf8(Options.at("--engine")),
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

int UeCommands::EditorBuildWitness(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	const UeHookTarget Target{.Engine = UeInvocation::EngineDirectory(Path::PathFromUtf8(Options.at("--engine"))),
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

int UeCommands::RunEditorSdkTask(const CommandArguments& Command)
{
	const auto Task = Path::PathFromUtf8(Command.Options.at("--task"));
	if (Command.Name == "validate-editor-sdk-inputs")
	{
		EditorSdkTask::ValidatePublishInputs(Task);
	}
	else
	{
		EditorSdkTask::Run(Task);
	}
	return 0;
}

int UeCommands::GuardHost(const CommandArguments& Command)
{
	UeHostRules::Guard(fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Command.Options.at("--project")))));
	return 0;
}

int UeCommands::StageHostSources(const CommandArguments& Command)
{
	UeHostRules::StageSources(fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Command.Options.at("--project")))),
	                          Command.Options.at("--target"), Command.Options.at("--platform"),
	                          Command.Options.at("--configuration"));
	return 0;
}

int UeCommands::BuildProject(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	UeProjectBuild::Build(std::move(Target));
	return 0;
}

int UeCommands::BuildDevelopmentHost(const CommandArguments& Command)
{
	UeHookTarget Target;
	Target.Engine = Path::PathFromUtf8(Command.Options.at("--engine"));
	Target.Project = Path::PathFromUtf8(Command.Options.at("--project"));
	const auto Sdk = Command.Options.find("--sdk-plugin");
	const auto Plugin = Sdk == Command.Options.end()
	                        ? fs::path{}
	                        : fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(Sdk->second)));
	const auto Result =
	    UeProjectBuild::BuildDevelopment(Target, Path::PathFromUtf8(Command.Options.at("--workspace")), Plugin);
	std::cout << Result.dump(2) << '\n';
	return std::cout ? 0 : 1;
}

int UeCommands::PrepareMetadata(const CommandArguments& Command)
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

int UeCommands::ProcessNativeBuildMetadata(const CommandArguments& Command)
{
	std::cout << MetadataBundle::ProcessNativeBuild(
	                 ContextDocument::ReadJson(Path::PathFromUtf8(Command.Options.at("--request"))))
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}

int UeCommands::ValidateMetadata(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	Target.Metadata = Path::PathFromUtf8(Command.Options.at("--metadata"));
	Target.SourceCommit = Command.Options.at("--commit");
	Target.EngineCommit = Command.Options.at("--engine-commit");
	if (Command.Name == "import-ue-metadata")
	{
		MetadataBundle::Consume(Target, UeHookBuild::MetadataInputs(Target));
	}
	else
	{
		MetadataBundle::Validate(Target);
	}
	return 0;
}

int UeCommands::ExportUeActions(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	const auto Phase = Command.Options.at("--phase");
	if (Phase != "prepare" && Phase != "resume")
	{
		throw std::runtime_error("export-ue-actions requires --phase prepare or resume.");
	}
	UeHookBuild::ExportGameActions(Target, Path::PathFromUtf8(Command.Options.at("--actions")), Phase == "prepare");
	return 0;
}

int UeCommands::ExecuteUeActions(const CommandArguments& Command)
{
	auto Target = ReadTarget(Command);
	Target.Configuration = Command.Options.at("--configuration");
	UeHookBuild::ExecuteGameActions(Target, Path::PathFromUtf8(Command.Options.at("--actions")));
	return 0;
}

int UeCommands::RewriteNativeCompileActions(const CommandArguments& Command)
{
	UeHookBuild::RewriteNativeCompileActions(Path::PathFromUtf8(Command.Options.at("--actions")));
	return 0;
}

int UeCommands::BuildTarget(const CommandArguments& Command)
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
	UeHookBuild::Run(Target);
	return 0;
}

int UeCommands::RefreshWatches(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	UeBuildAdapter::RefreshUeWatches(Path::PathFromUtf8(Options.at("--contexts")));
	return 0;
}

int UeCommands::FinalizeTarget(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	std::cout << UeBuildAdapter::FinalizeUeTarget(Path::PathFromUtf8(Options.at("--contexts")),
	                                              Path::PathFromUtf8(Options.at("--ue-target-receipt")))
	                 .dump(2)
	          << '\n';
	return std::cout ? 0 : 1;
}
} // namespace Mod::BuildTool
