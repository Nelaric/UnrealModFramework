// Copyright (c) 2026 Nelaric Contributors
/** @file Application.cpp
 * @brief Selects the validated operation and dispatches to the corresponding workflow.
 */
#include "Application.h"

#include "Analysis/Declarations/Generation/TargetGeneration.h"
#include "Analysis/Hooks/Rewrite/HookSourceWriter.h"
#include "App/CommandLineParser.h"
#include "App/Header/OptionsCheck.h"
#include "App/Header/ScanCommand.h"
#include "App/HostBuild/InspectionCommands.h"
#include "App/HostBuild/UECommands.h"
#include "App/SDK/ResultOutput.h"
#include "Common/Hash/Hash.h"
#include "Host/Files/Path.h"
#include "HostBuild/Unreal/EditorBuildState.h"
#include "SDK/Bundle/SDKBundle.h"
#include "SDK/Editor/EditorPlugin.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Packaging/ReleaseSDK.h"
#include "SDK/Packaging/SDKBuild.h"
#include "Unreal/UnrealHost.h"
#include "Workflows/DevelopmentSDK.h"

#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace Mod::Tools
{
namespace fs = std::filesystem;

namespace
{
constexpr std::string_view Version = "0.1.0";
constexpr int SyntaxErrorStatus = 64;
} // namespace

int Application::Run(std::span<const std::string> Argv)
{
	Invocation Selected{Invocation::Action::Help};
	try
	{
		Selected = CommandLineParser::Parse(Argv.empty() ? Argv : Argv.subspan(1));
		switch (Selected.RequestedAction)
		{
		case Invocation::Action::Help:
			return ShowHelp(Selected.Group, Selected.Command);
		case Invocation::Action::Version:
			return ShowVersion();
		case Invocation::Action::Execute:
			break;
		}

		const auto Command = Selected.Command->Id;
		const auto& Arguments = Selected.Options;
		switch (Selected.Group->Id)
		{
		case CommandGroup::Header:
			return RunHeader(Command, Arguments);
		case CommandGroup::Source:
			return RunSource(Arguments);
		case CommandGroup::Build:
			return RunBuild(Command, Arguments);
		case CommandGroup::SDK:
			return RunSDK(Command, Arguments);
		}
	}
	catch (const CommandLineError& Error)
	{
		std::cerr << Error.what() << '\n';
		return SyntaxErrorStatus;
	}
	catch (const std::exception& Error)
	{
		if (Selected.Group && Selected.Group->Id == CommandGroup::SDK)
		{
			return SDKTool::ResultOutput::ReportFailure(Error);
		}
		std::cerr << "ModTool";
		if (Selected.Command)
		{
			std::cerr << ' ' << Selected.Group->Name << ' ' << Selected.Command->Name;
		}
		std::cerr << ": error: " << Error.what() << '\n';
		return 1;
	}
	return 1;
}

int Application::ShowHelp(const GroupDefinition* Group, const CommandDefinition* Command)
{
	WriteCommandHelp(std::cout, Group, Command);
	return std::cout ? 0 : 1;
}

int Application::ShowVersion()
{
	std::cout << "ModTool " << Version << '\n';
	return std::cout ? 0 : 1;
}

int Application::RunHeader(CommandId Command, const ParsedOptions& Arguments)
{
	switch (Command)
	{
	case CommandId::Generate:
		HeaderTool::GenerateTargetArtifacts(Arguments.Path(Options::Request));
		return 0;
	case CommandId::Scan:
		return HeaderTool::ScanCommand::RunScan(Arguments.Path(Options::Project),
		                                        Arguments.Path(Options::MetadataOptions));
	case CommandId::CheckMetadataOptions:
		return HeaderTool::OptionsCheck::CheckOptions(Arguments.Path(Options::Project),
		                                              Arguments.Path(Options::MetadataOptions));
	default:
		throw std::logic_error("Invalid command in the header group.");
	}
}

int Application::RunSource(const ParsedOptions& Arguments)
{
	const bool bValidateOnly = Arguments.Text(Options::HookMode) == "validate";
	SourceTool::HookSourceWriter::Rewrite(Arguments.Path(Options::Request), bValidateOnly);
	return std::cout ? 0 : 1;
}

int Application::RunBuild(CommandId Command, const ParsedOptions& Arguments)
{
	using BuildTool::EditorBuildState;
	using BuildTool::InspectionCommands;
	using BuildTool::UECommands;
	switch (Command)
	{
	case CommandId::BuildProjectHost:
		return UECommands::BuildProject(Arguments);
	case CommandId::BuildDevelopmentHost:
		return UECommands::BuildDevelopmentHost(Arguments);
	case CommandId::PrepareMetadata:
		return UECommands::PrepareMetadata(Arguments);
	case CommandId::ValidateMetadata:
		return UECommands::ValidateMetadata(Arguments);
	case CommandId::ImportMetadata:
		return UECommands::ImportMetadata(Arguments);
	case CommandId::BuildTargetFromMetadata:
		return UECommands::BuildTarget(Arguments);
	case CommandId::HashFile:
		std::cout << BuildTool::Hash::HashFile(Arguments.Path(Options::File)) << '\n';
		return std::cout ? 0 : 1;
	case CommandId::InspectArchive:
		return InspectionCommands::InspectArchive(Arguments);
	case CommandId::InspectExtension:
		return InspectionCommands::InspectExtension(Arguments);
	case CommandId::InspectBinary:
		return InspectionCommands::InspectBinary(Arguments);
	case CommandId::ProcessNativeMetadata:
		return UECommands::ProcessNativeBuildMetadata(Arguments);
	case CommandId::RewriteCompileActions:
		return UECommands::RewriteNativeCompileActions(Arguments);
	case CommandId::StageHostSources:
		return UECommands::StageHostSources(Arguments);
	case CommandId::RefreshGenerationWatches:
		return UECommands::RefreshWatches(Arguments);
	case CommandId::FinalizeTarget:
		return UECommands::FinalizeTarget(Arguments);
	case CommandId::CaptureEditorInputs:
		return UECommands::WriteEditorBuildEvidence(Arguments, EditorBuildState::Capture);
	case CommandId::RecordEditorBuild:
		return UECommands::WriteEditorBuildEvidence(Arguments, EditorBuildState::Record);
	default:
		throw std::logic_error("Invalid command in the build group.");
	}
}

int Application::RunSDK(CommandId Command, const ParsedOptions& Arguments)
{
	using namespace SDKTool;
	using BuildTool::Path;
	switch (Command)
	{
	case CommandId::PlanBundle:
		return ResultOutput::ExecuteWithResult({}, [&] { return SDKBuild(Arguments.Path(Options::Project)).Plan(); });
	case CommandId::BuildBundle:
		return ResultOutput::ExecuteWithResult(
		    {}, [&] { return DevelopmentSDK::BuildExisting(Arguments.Path(Options::Project)); });
	case CommandId::BuildDevelopmentSDK:
		return ResultOutput::ExecuteWithResult(
		    {},
		    [&] { return DevelopmentSDK::Build(Arguments.Path(Options::Project), Arguments.Path(Options::Engine)); });
	case CommandId::BuildAuthorSDK:
		return ResultOutput::ExecuteWithResult(
		    {}, [&]
		    { return DevelopmentSDK::BuildAuthor(Arguments.Path(Options::Project), Arguments.Path(Options::Engine)); });
	case CommandId::PublishGameRelease:
		return ResultOutput::ExecuteWithResult(
		    {},
		    [&]
		    {
			    return ReleaseSDK::Publish(Arguments.Path(Options::Bundle), Arguments.Path(Options::HostLinkReceipt),
			                               Arguments.Path(Options::AssetRegistry),
			                               Arguments.Path(Options::StagedProject), Arguments.Path(Options::Support),
			                               Arguments.Path(Options::ReleaseOutput));
		    });
	case CommandId::BuildEditorPlugin:
	{
		const auto Architecture = Arguments.Text(Options::Architecture);
		if (Architecture != "x64" && Architecture != "arm64")
		{
			throw std::runtime_error("The installed Editor plugin supports x64 and arm64 architectures.");
		}
		const EditorBuild Editor{
		    .Dotnet = fs::canonical(Arguments.Path(Options::Dotnet)),
		    .AutomationTool = fs::canonical(Arguments.Path(Options::AutomationTool)),
		    .Platform = UnrealHost::Platform,
		    .Architecture = std::string(Architecture),
		    .BuildId = JsonDocument::Text(JsonDocument::ReadJson(Arguments.Path(Options::EditorModules)), "BuildId"),
		    .CancellationFile = {},
		};
		EditorPlugin::BuildEditorPlugin(Editor, Arguments.Path(Options::Package));
		return 0;
	}
	case CommandId::InspectBundle:
	{
		const auto Bundle = fs::canonical(Arguments.Path(Options::Bundle));
		fs::path Output;
		if (const auto* Destination = Arguments.FindPath(Options::InspectionOutput))
		{
			Output = fs::weakly_canonical(fs::absolute(*Destination));
			if (Path::IsInside(Output, Bundle))
			{
				throw std::runtime_error("Inspection output must be outside the inspected bundle.");
			}
		}
		return ResultOutput::ExecuteWithResult(Output, [&] { return SDKBundle::InspectSDK(Bundle); });
	}
	default:
		throw std::logic_error("Invalid command in the sdk group.");
	}
}
} // namespace Mod::Tools
