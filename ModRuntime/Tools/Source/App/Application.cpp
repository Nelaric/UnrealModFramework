// Copyright (c) 2026 Nelaric Contributors
#include "Application.h"

#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Generation/TargetGeneration.h"
#include "Analysis/Hooks/Rewrite/HookSourceWriter.h"
#include "App/Header/OptionsCheck.h"
#include "App/Header/ScanCommand.h"
#include "App/HostBuild/CommandArguments.h"
#include "App/HostBuild/HashCommand.h"
#include "App/HostBuild/InspectionCommands.h"
#include "App/HostBuild/UECommands.h"
#include "App/HostBuild/Version.h"
#include "App/SDK/EditorBuildCommand.h"
#include "App/SDK/ResultOutput.h"
#include "App/SDK/SDKBuildCommands.h"
#include "App/SDK/SDKInspectCommand.h"
#include "App/Source/HostLinkHeader.h"
#include "Host/Files/Path.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::Tools
{
int Application::Run(const std::vector<std::string>& Argv)
{
	if (Argv.size() < 2)
	{
		return ShowHelp();
	}

	const auto& GroupOrOption = Argv[1];
	if (GroupOrOption == "--help")
	{
		return ShowHelp();
	}
	if (GroupOrOption == "--version")
	{
		return ShowVersion();
	}

	const auto Arguments = std::span(Argv).subspan(2);
	try
	{
		if (GroupOrOption == "header")
		{
			return RunHeader(Arguments);
		}
		if (GroupOrOption == "source")
		{
			return RunSource(Arguments);
		}
		if (GroupOrOption == "build")
		{
			return RunBuild(Arguments);
		}
		if (GroupOrOption == "sdk")
		{
			return RunSDK(Arguments);
		}

		std::cerr << "ModTool: error: unknown command group " << GroupOrOption << '\n';
		return 1;
	}
	catch (const std::exception& Error)
	{
		if (GroupOrOption == "sdk")
		{
			return SDKTool::ResultOutput::ReportFailure(Error);
		}
		std::cerr << "ModTool " << GroupOrOption << ": error: " << Error.what() << '\n';
		return 1;
	}
}

int Application::ShowHelp()
{
	std::cout << "Usage: ModTool <header|source|build|sdk> <command>\n"
	             "       ModTool --help | --version\n"
	             "Use ModTool <group> --help for group commands.\n";
	return 0;
}

int Application::ShowVersion()
{
	std::cout << "ModTool 0.1.0\n";
	return 0;
}

namespace
{
int ShowHeaderHelp()
{
	std::cout << R"(ModTool header - scan Mod export declarations

Usage:
  ModTool header scan <file.uproject|directory> <metadata-options.json>
  ModTool header generate <GenerationRequest.json>
  ModTool header check-options <file.uproject|directory> <metadata-options.json>
  ModTool header --help

generate resolves active API, Hook, and Event markers with libclang and a compilation
database. The build input pins modules, translation units, stable type identities,
Target context and analysis arguments. It emits SDK views, concrete host bridges,
compile verification, a contract and a complete manifest at fixed output paths.
The target build rules select MBT or UBT to compile the generated host code.
The UHT generation request supplies the build input and resolved paths for the target.
The backend supports public UObject instance methods on GameThread, scalar
and UObject pointer inputs, and scalar/void or World-scoped UObject pointer returns.
FullView selects parameter classes for public instance method generation.
Object returns use the explicitly selected ErrorIfNull projection.
World Hook and Event contracts support float, double, int32, int64, bool, and byte.
A Hook takes one scalar and returns the same type. An Event takes one scalar
and returns void. A Blueprint export snapshot adds scalar API, Hook, and Event
declarations extracted by the Editor commandlet.

When a project directory is supplied, it must contain exactly one .uproject.
scan reads the Source trees of the project and its project plugins.
scan writes its JSON report to stdout.
MOD_EXPORT_HOOK() exports Pre, On and Post. NoPre, NoOn and NoPost each omit that stage.
CompatibleNames = ("FormerName") retains former Hook IDs with the same stage policy.
Choices come from the UE ModExportOptions commandlet, not Blueprint assets.
UHT stores its default snapshot at Intermediate/ModTools/ModHeaderTool/MetadataOptions.json.
Invalid metadata or stale catalogs produce "file"(line,column) diagnostics and
return 1 without writing a scan report.

check-options exits with 2 if the catalog is missing, stale, or uses a different schema.

scan is a lexical scan of MOD_EXPORT_API, MOD_EXPORT_EVENT and MOD_EXPORT_HOOK.
Markers in editor-only WITH_EDITOR branches are ignored. Other conditional
branches are scanned lexically. AST types, declaration binding and availability
are not checked.
Line and column numbers are one-based; columns and offsets count UTF-8 bytes.
Exit codes: 0 = success, 1 = command-line, configuration, source or I/O error.
)";
	return std::cout ? 0 : 1;
}
} // namespace

int Application::RunHeader(std::span<const std::string> Arguments)
{
	const auto IsHelp = [](const std::string& Argument) { return Argument == "--help" || Argument == "-h"; };
	if (Arguments.empty())
	{
		return ShowHeaderHelp();
	}
	const auto& CommandName = Arguments.front();
	const auto Operands = Arguments.subspan(1);
	if (Operands.empty() && IsHelp(CommandName))
	{
		return ShowHeaderHelp();
	}

	const bool bScan = CommandName == "scan";
	const bool bCheckOptions = CommandName == "check-options";
	const bool bGenerate = CommandName == "generate";
	if (!bScan && !bCheckOptions && !bGenerate)
	{
		throw std::runtime_error("Unknown command '" + CommandName + "'. Use --help for usage.");
	}
	if (Operands.size() == 1 && IsHelp(Operands.front()))
	{
		return ShowHeaderHelp();
	}
	const auto ExpectedOperandCount = bGenerate ? 1u : 2u;
	if (Operands.size() != ExpectedOperandCount ||
	    std::ranges::any_of(Operands,
	                        [](const std::string& Argument) { return Argument.empty() || Argument.starts_with("--"); }))
	{
		throw std::runtime_error("Invalid arguments for '" + CommandName + "'. Use --help for usage.");
	}

	if (bGenerate)
	{
		const auto RequestFile = HeaderTool::Path::PathFromUtf8(Operands.front());
		HeaderTool::GenerateTargetArtifacts(RequestFile);
		return 0;
	}
	const auto ProjectPath = HeaderTool::Path::PathFromUtf8(Operands[0]);
	const auto MetadataOptionsFile = HeaderTool::Path::PathFromUtf8(Operands[1]);
	return bScan ? HeaderTool::ScanCommand::RunScan(ProjectPath, MetadataOptionsFile)
	             : HeaderTool::OptionsCheck::CheckOptions(ProjectPath, MetadataOptionsFile);
}

namespace
{
int ShowSourceHelp()
{
	std::cout << R"(Usage:
  ModTool source generate-host-link <owner-module> <output-header>
  ModTool source rewrite-hooks <HookSourceRequest.json>
  ModTool source validate-hooks <HookSourceRequest.json>
  ModTool source --help | --version

generate-host-link writes the Win64 x64 MSVC header that retains an MHT host archive.
rewrite-hooks reports the rewritten game translation units using their real compiler commands.
)";
	return std::cout ? 0 : 1;
}

int RunHostLinkCommand(std::span<const std::string> Operands)
{
	if (Operands.size() < 2 || Operands[0].empty() || Operands[1].empty())
	{
		throw std::runtime_error("Usage: ModTool source generate-host-link <owner-module> <output-header>");
	}
	const auto& OwnerModule = Operands[0];
	const auto& OutputHeader = Operands[1];
	const auto HookWitnesses = Operands.subspan(2);
	SourceTool::HostLinkHeader::GenerateHostLink(OwnerModule, OutputHeader, HookWitnesses);
	return 0;
}

} // namespace

int Application::RunSource(std::span<const std::string> Arguments)
{
	if (Arguments.empty())
	{
		return ShowSourceHelp();
	}
	const auto& CommandName = Arguments.front();
	const auto Operands = Arguments.subspan(1);
	if (Operands.empty() && (CommandName == "--help" || CommandName == "-h"))
	{
		return ShowSourceHelp();
	}
	if (Operands.empty() && CommandName == "--version")
	{
		std::cout << "ModSourceTool 0.1.0\n";
		return std::cout ? 0 : 1;
	}
	if (CommandName == "generate-host-link")
	{
		return RunHostLinkCommand(Operands);
	}
	const bool bValidateOnly = CommandName == "validate-hooks";
	if ((CommandName == "rewrite-hooks" || bValidateOnly) && Operands.size() == 1)
	{
		const auto HookRequestFile = Mod::BuildTool::Path::PathFromUtf8(Operands.front());
		SourceTool::HookSourceWriter::Rewrite(HookRequestFile, bValidateOnly);
		return std::cout ? 0 : 1;
	}
	throw std::runtime_error("Unknown command or invalid arguments. Use --help.");
}

namespace
{
using BuildTool::CommandArguments;
using BuildTool::HashCommand;
using BuildTool::InspectionCommands;
using BuildTool::ToolVersion;
using BuildTool::UECommands;

void ShowBuildHelp()
{
	std::cout << "ModTool build " << ToolVersion << R"( - build Unreal targets and inspect artifacts

Usage:
  ModTool build editor-sdk-task --task <Editor-created Task.json>
  ModTool build build-project-host --engine <path> --project <project.uproject> --target <target>
                                  --platform <platform> --configuration <configuration> --architecture <architecture>
  ModTool build build-development-host --engine <path> --project <project.uproject> --workspace <directory>
  ModTool build prepare-author-sdk-contracts --engine <path> --project <project.uproject>
  ModTool build verify-development-runtime --engine <path> --project <project.uproject> --workspace <directory>
                                          --sdk-plugin <generated-sdk.uplugin>
  ModTool build prepare-metadata --engine <path> --project <project.uproject> --target <editor>
                                 --platform <platform> --architecture <architecture>
                                 --commit <sha> --engine-commit <sha> --output <bundle>
  ModTool build prepare-editor-bootstrap --engine <path> --project <project.uproject> --target <editor>
                                         --platform <platform> --configuration Development --architecture <architecture>
                                         --commit <sha> --engine-commit <sha> --output <bundle>
  ModTool build export-metadata --engine <path> --project <project.uproject> --target <editor>
                                --platform <platform> --configuration Development --architecture <architecture>
                                --commit <sha> --engine-commit <sha> --output <bundle>
  ModTool build validate-metadata --engine <path> --project <project.uproject> --target <target>
                                  --platform <platform> --configuration <configuration>
                                  --architecture <architecture> --commit <sha> --engine-commit <sha>
                                  --metadata <bundle>
  ModTool build build-ue-target --engine <path> --project <project.uproject> --target <target>
                               --platform <platform> --configuration <configuration>
                               --architecture <architecture> --mode <normal|rebuild>
                               --commit <sha> --engine-commit <sha> --metadata <bundle>
  ModTool build import-ue-metadata --engine <path> --project <project.uproject> --target <game>
                                   --platform <platform> --configuration <configuration>
                                   --architecture <architecture> --commit <sha> --engine-commit <sha>
                                   --metadata <bundle>
  ModTool build export-ue-actions --engine <path> --project <project.uproject> --target <game>
                                  --platform <platform> --configuration Development --architecture <architecture>
                                  --phase <prepare|resume> --actions <action-graph.json>
  ModTool build execute-ue-actions --engine <path> --project <project.uproject> --target <game>
                                   --platform <platform> --configuration Development --architecture <architecture>
                                   --actions <action-graph.json>
  ModTool build finalize-ue-target --contexts <contexts.json> --ue-target-receipt <target.target>
  ModTool build refresh-ue-watches --contexts <contexts.json>
  ModTool build hash-file --file <path>
  ModTool build inspect-archive --file <archive> --platform <Win64|Linux|Mac>
                              --architecture <x64|arm64> --anchor <symbol>
  ModTool build inspect-extension --file <image> --platform <UBT platform> --architecture <x64|arm64>
  ModTool build inspect-binary --file <image> --platform <Win64|Linux|Mac>
                             --architecture <x64|arm64> --kind <Executable|DynamicLibrary>
  ModTool build --help | --version

build-ue-target runs UBT for one architecture with the generated Hook sources.
JSON results use stdout. Compiler diagnostics use stderr.
Exit codes: 0 = success, 1 = invalid input/build failure/stale verification.
)";
}

struct BuildCommand
{
	std::string_view Name;
	std::initializer_list<std::string_view> RequiredOptions;
	int (*Execute)(const CommandArguments&);
};

const BuildCommand& FindBuildCommand(const std::string& Name)
{
	static const BuildCommand Commands[] = {
	    {"build-project-host",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture"},
	     UECommands::BuildProject},
	    {"build-development-host", {"--engine", "--project", "--workspace"}, UECommands::BuildDevelopmentHost},
	    {"prepare-author-sdk-contracts", {"--engine", "--project"}, UECommands::PrepareAuthorContracts},
	    {"verify-development-runtime",
	     {"--engine", "--project", "--workspace", "--sdk-plugin"},
	     UECommands::BuildDevelopmentHost},
	    {"prepare-metadata",
	     {"--engine", "--project", "--target", "--platform", "--architecture", "--commit", "--engine-commit",
	      "--output"},
	     UECommands::PrepareMetadata},
	    {"prepare-editor-bootstrap",
	     {"--engine", "--project", "--target", "--platform", "--architecture", "--configuration", "--commit",
	      "--engine-commit", "--output"},
	     UECommands::PrepareMetadata},
	    {"export-metadata",
	     {"--engine", "--project", "--target", "--platform", "--architecture", "--configuration", "--commit",
	      "--engine-commit", "--output"},
	     UECommands::PrepareMetadata},
	    {"validate-metadata",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture", "--commit",
	      "--engine-commit", "--metadata"},
	     UECommands::ValidateMetadata},
	    {"import-ue-metadata",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture", "--commit",
	      "--engine-commit", "--metadata"},
	     UECommands::ValidateMetadata},
	    {"export-ue-actions",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture", "--phase",
	      "--actions"},
	     UECommands::ExportUEActions},
	    {"execute-ue-actions",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture", "--actions"},
	     UECommands::ExecuteUEActions},
	    {"rewrite-ue-compile-actions", {"--actions"}, UECommands::RewriteNativeCompileActions},
	    {"process-native-ue-metadata", {"--request"}, UECommands::ProcessNativeBuildMetadata},
	    {"build-ue-target",
	     {"--engine", "--project", "--target", "--platform", "--configuration", "--architecture", "--mode", "--commit",
	      "--engine-commit", "--metadata"},
	     UECommands::BuildTarget},
	    {"finalize-ue-target", {"--contexts", "--ue-target-receipt"}, UECommands::FinalizeTarget},
	    {"refresh-ue-watches", {"--contexts"}, UECommands::RefreshWatches},
	    {"editor-sdk-task", {"--task"}, UECommands::RunEditorSDKTask},
	    {"validate-editor-sdk-inputs", {"--task"}, UECommands::RunEditorSDKTask},
	    {"capture-editor-inputs",
	     {"--engine", "--project", "--target", "--platform", "--configuration"},
	     UECommands::EditorBuildWitness},
	    {"record-editor-build",
	     {"--engine", "--project", "--target", "--platform", "--configuration"},
	     UECommands::EditorBuildWitness},
	    {"stage-ue-host-sources",
	     {"--project", "--target", "--platform", "--configuration"},
	     UECommands::StageHostSources},
	    {"hash-file", {"--file"}, HashCommand::HashInput},
	    {"inspect-archive", {"--file", "--platform", "--architecture", "--anchor"}, InspectionCommands::InspectArchive},
	    {"inspect-extension", {"--file", "--platform", "--architecture"}, InspectionCommands::InspectExtension},
	    {"inspect-binary", {"--file", "--platform", "--architecture", "--kind"}, InspectionCommands::InspectBinary},
	};

	const auto SelectedCommand = std::ranges::find(Commands, std::string_view(Name), &BuildCommand::Name);
	if (SelectedCommand == std::end(Commands))
	{
		throw std::runtime_error("Unknown command '" + Name + "'. Use --help.");
	}
	return *SelectedCommand;
}

CommandArguments ParseBuildOptions(std::span<const std::string> OptionTokens, const BuildCommand& Command)
{
	CommandArguments Parsed{std::string(Command.Name), {}};
	for (std::size_t OptionIndex = 0; OptionIndex < OptionTokens.size(); OptionIndex += 2)
	{
		const auto& OptionName = OptionTokens[OptionIndex];
		const auto ValueIndex = OptionIndex + 1;
		const bool bAllowed =
		    std::ranges::find(Command.RequiredOptions, std::string_view(OptionName)) != Command.RequiredOptions.end();
		const bool bHasValue = ValueIndex < OptionTokens.size() && !OptionTokens[ValueIndex].empty() &&
		                       !OptionTokens[ValueIndex].starts_with("--");
		if (!bAllowed || !bHasValue || Parsed.Options.contains(OptionName))
		{
			throw std::runtime_error("Unknown, duplicate, or missing-value option: " + OptionName);
		}
		Parsed.Options.emplace(OptionName, OptionTokens[ValueIndex]);
	}
	for (const auto RequiredOption : Command.RequiredOptions)
	{
		if (!Parsed.Options.contains(std::string(RequiredOption)))
		{
			throw std::runtime_error(Parsed.Name + " requires " + std::string(RequiredOption) + ".");
		}
	}
	return Parsed;
}

} // namespace

int Application::RunBuild(std::span<const std::string> Arguments)
{
	if (Arguments.empty())
	{
		ShowBuildHelp();
		return 0;
	}
	const auto& CommandOrOption = Arguments.front();
	const auto OptionTokens = Arguments.subspan(1);
	if (OptionTokens.empty() && (CommandOrOption == "--help" || CommandOrOption == "-h"))
	{
		ShowBuildHelp();
		return 0;
	}
	if (OptionTokens.empty() && CommandOrOption == "--version")
	{
		std::cout << "ModTool build " << ToolVersion << '\n';
		return 0;
	}
	const auto& SelectedCommand = FindBuildCommand(CommandOrOption);
	const auto Parsed = ParseBuildOptions(OptionTokens, SelectedCommand);
	return SelectedCommand.Execute(Parsed);
}

namespace
{
using SDKTool::EditorBuildCommand;
using SDKTool::SDKBuildCommands;
using SDKTool::SDKInspectCommand;
using Options = std::map<std::string, std::string>;

int ShowSDKHelp()
{
	std::cout << R"(ModTool sdk 0.1.0 - build a game-specific authoring SDK

Usage:
  ModTool sdk plan
  ModTool sdk build
  ModTool sdk build-development --engine <path> --project <project.uproject>
  ModTool sdk build-author-sdk --engine <path> --project <project.uproject>
  ModTool sdk publish-game-release --bundle <directory> --link <host-link.json>
                                  --registry <AssetRegistry.bin> --stage-project <directory> --support <Support.json> --sdk <directory>
  ModTool sdk build-editor --package <directory>
                          --dotnet <host> --automation-tool <AutomationTool.dll>
                          --editor-modules <UnrealEditor.modules>
                          --architecture <x64|arm64>
  ModTool sdk inspect --bundle <directory> [--output <inspection.json>]
  ModTool sdk --help | --version

Run plan and build from the directory containing the game's .uproject.
The tool reads optional Config/ModSDK.json and UBT's generated SDK artifacts.
Contracts must contain complete, resolved projections.

The SDK adapter supports player object getters and typed instance methods,
including world-scoped host Blueprint APIs with scalar parameters and results.
IDs, names, types and native symbols come from the contract.

plan validates the requested UBT generations and shared Runtime inputs.
build calls UE AutomationTool, builds the SDK and independent developer
plugin, verifies their artifacts, then publishes a versioned bundle.
build-editor generates and packages the authoring plugin for the installed Editor.
Game integration compiles the shared Runtime and verifies final host bindings.

Progress and child diagnostics use stderr; the final JSON uses stdout or
--output. Exit codes: 0 success, 1 input/build failure, 130 cancelled.
)";
	return std::cout ? 0 : 1;
}

struct SDKCommand
{
	std::string_view Name;
	std::initializer_list<std::string_view> RequiredOptions;
	int (*Execute)(const Options&);
	bool bAcceptsOutputOption = false;
};

const SDKCommand& FindSDKCommand(const std::string& Name)
{
	static const SDKCommand Commands[] = {
	    {"plan", {}, SDKBuildCommands::PlanSDKCommand},
	    {"build", {}, SDKBuildCommands::BuildSDKCommand},
	    {"build-development", {"--engine", "--project"}, SDKBuildCommands::BuildDevelopmentCommand},
	    {"build-author-sdk", {"--engine", "--project"}, SDKBuildCommands::BuildAuthorCommand},
	    {.Name = "publish-game-release",
	     .RequiredOptions = {"--bundle", "--link", "--registry", "--stage-project", "--support", "--sdk"},
	     .Execute = SDKBuildCommands::PublishReleaseCommand},
	    {.Name = "inspect",
	     .RequiredOptions = {"--bundle"},
	     .Execute = SDKInspectCommand::InspectSDKCommand,
	     .bAcceptsOutputOption = true},
	    {"build-editor",
	     {"--architecture", "--automation-tool", "--dotnet", "--editor-modules", "--package"},
	     EditorBuildCommand::BuildEditorCommand},
	};

	const auto SelectedCommand = std::ranges::find(Commands, std::string_view(Name), &SDKCommand::Name);
	if (SelectedCommand == std::end(Commands))
	{
		throw std::runtime_error("Unknown command '" + Name + "'. Use --help.");
	}
	return *SelectedCommand;
}

Options ParseSDKOptions(std::span<const std::string> OptionTokens, const SDKCommand& Command)
{
	Options Parsed;
	for (std::size_t OptionIndex = 0; OptionIndex < OptionTokens.size(); OptionIndex += 2)
	{
		const auto& OptionName = OptionTokens[OptionIndex];

		const bool bRequired =
		    std::ranges::find(Command.RequiredOptions, std::string_view(OptionName)) != Command.RequiredOptions.end();
		const bool bAllowed = bRequired || (OptionName == "--output" && Command.bAcceptsOutputOption);
		const auto ValueIndex = OptionIndex + 1;
		if (!bAllowed || Parsed.contains(OptionName) || ValueIndex == OptionTokens.size() ||
		    OptionTokens[ValueIndex].empty() || OptionTokens[ValueIndex].starts_with("--"))
		{
			throw std::runtime_error("Unknown, duplicate, or missing-value option: " + OptionName);
		}
		Parsed.emplace(OptionName, OptionTokens[ValueIndex]);
	}
	for (const auto RequiredOption : Command.RequiredOptions)
	{
		if (!Parsed.contains(std::string(RequiredOption)))
		{
			throw std::runtime_error("Required option: " + std::string(RequiredOption));
		}
	}
	return Parsed;
}

} // namespace

int Application::RunSDK(std::span<const std::string> Arguments)
{
	if (Arguments.empty())
	{
		return ShowSDKHelp();
	}
	const auto& CommandOrOption = Arguments.front();
	const auto OptionTokens = Arguments.subspan(1);
	if (OptionTokens.empty() && (CommandOrOption == "--help" || CommandOrOption == "-h"))
	{
		return ShowSDKHelp();
	}
	if (OptionTokens.empty() && CommandOrOption == "--version")
	{
		std::cout << "ModTool sdk 0.1.0\n";
		return 0;
	}
	const auto& SelectedCommand = FindSDKCommand(CommandOrOption);
	const auto Parsed = ParseSDKOptions(OptionTokens, SelectedCommand);
	return SelectedCommand.Execute(Parsed);
}
} // namespace Mod::Tools
