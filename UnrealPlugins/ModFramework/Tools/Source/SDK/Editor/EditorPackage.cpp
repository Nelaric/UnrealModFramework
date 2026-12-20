// Copyright (c) 2026 Nelaric Contributors
#include "EditorPackage.h"
#include "Host/Files/File.h"

#include "Host/Files/Executable.h"
#include "Host/Files/Path.h"
#include "Target/Binary/BinaryInspector.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Editor/AuthorToolchains.h"
#include "SDK/Editor/PluginSources.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Process/ToolProcess.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path EditorPackage::FindUnrealBuildTool(const fs::path& AutomationTool)
{
	const fs::path UBT = AutomationTool.parent_path().parent_path() / "UnrealBuildTool" / "UnrealBuildTool.dll";
	if (!fs::is_regular_file(UBT))
	{
		throw std::runtime_error("Missing UnrealBuildTool next to the supplied AutomationTool assembly.");
	}
	return UBT;
}

void EditorPackage::BuildPlugin(const EditorBuild& Editor, const fs::path& Plugin, const fs::path& Host,
                                bool bEnableByDefault)
{
	using Mod::BuildTool::File;
	using Mod::BuildTool::Path;
	const fs::path UBT = FindUnrealBuildTool(Editor.AutomationTool);
	const fs::path Engine = UBT.parent_path().parent_path().parent_path().parent_path();
	const fs::path Package = Plugin.parent_path();
	const fs::path Project = Host / "AuthoringSDK.uproject";
	const fs::path BuiltPlugin = Host / "Plugins" / Plugin.stem();
	StageFiles::CopyFile(Plugin, BuiltPlugin / Plugin.filename());
	for (const char* Name : {"Source", "Config", "Content", "Resources", "Shaders", "Platforms"})
	{
		if (fs::is_directory(Path::FileSystemPath(Package / Name)))
		{
			StageFiles::CopyTree(Package / Name, BuiltPlugin / Name);
		}
	}
	const Json ProjectDescriptor = {
	    {"FileVersion", 3},
	    {"DisableEnginePluginsByDefault", true},
	    {"Modules", Json::array({{{"Name", "AuthoringSDK"}, {"Type", "Runtime"}, {"LoadingPhase", "Default"}}})},
	    {"Plugins", Json::array({{{"Name", Path::PathToUtf8(Plugin.stem())}, {"Enabled", true}}})}};
	File::WriteFileAtomically(Project, ProjectDescriptor.dump(2) + "\n");
	// Use a project Editor target to limit module enumeration and match the shared UnrealEditor build environment.
	File::WriteFileAtomically(Host / "Source" / "AuthoringSDKEditor.Target.cs",
	                          "// Copyright (c) 2026 Nelaric Contributors\nusing UnrealBuildTool;\n"
	                          "public class AuthoringSDKEditorTarget : TargetRules\n"
	                          "{\n"
	                          "    public AuthoringSDKEditorTarget(TargetInfo Target) : base(Target)\n"
	                          "    {\n"
	                          "        Type = TargetType.Editor;\n"
	                          "        DefaultBuildSettings = BuildSettingsVersion.Latest;\n"
	                          "        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;\n"
	                          "        ExtraModuleNames.Add(\"AuthoringSDK\");\n"
	                          "    }\n"
	                          "}\n");
	File::WriteFileAtomically(Host / "Source" / "AuthoringSDK" / "AuthoringSDK.Build.cs",
	                          "// Copyright (c) 2026 Nelaric Contributors\nusing UnrealBuildTool;\n"
	                          "public class AuthoringSDK : ModuleRules\n"
	                          "{\n"
	                          "    public AuthoringSDK(ReadOnlyTargetRules Target) : base(Target)\n"
	                          "    {\n"
	                          "        PrivateDependencyModuleNames.Add(\"Core\");\n"
	                          "    }\n"
	                          "}\n");
	File::WriteFileAtomically(
	    Host / "Source" / "AuthoringSDK" / "AuthoringSDK.cpp",
	    "// Copyright (c) 2026 Nelaric Contributors\n#include \"Modules/ModuleManager.h\"\n"
	    "IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, AuthoringSDK, \"AuthoringSDK\");\n");

	// Generators are compiled into the trusted author editor. Run them once, before
	// the build host disappears, never from a Mod project or during game startup.
	const auto Adapters = BuiltPlugin / "Source/DevelopmentEditor/Private/Packaging/Adapters";
	const bool GenerateResources = fs::is_directory(Adapters) &&
	                               std::ranges::any_of(fs::directory_iterator(Adapters), [](const auto& Entry)
	                                                   { return fs::is_regular_file(Entry.path() / "GenerateSDK.h"); });
	// This disposable host shares the installed editor executable with live
	// projects, but none of their modules. Keep its build out of IDE reloads.
	std::vector<std::string> Arguments{Path::PathToUtf8(UBT),
	                                   "AuthoringSDKEditor",
	                                   Editor.Platform,
	                                   "Development",
	                                   "-Project=" + Path::PathToUtf8(Project),
	                                   "-Architecture=" + Editor.Architecture,
	                                   "-NoEngineChanges",
	                                   "-NoHotReload",
	                                   "-NoHotReloadFromIDE",
	                                   "-WaitMutex",
	                                   "-NoUBTMakefiles",
	                                   "-NoUBA",
	                                   "-NoPCH",
	                                   "-NoSharedPCH",
	                                   "-DisableUnity",
	                                   "-Log=" + Path::PathToUtf8(Host / "Build.log")};
	// -Plugin limits UBT to that plugin's products. The commandlet also needs the project module
	// and, for separate editor plugins, its GameExport dependency.
	if (!GenerateResources)
	{
		Arguments.emplace_back("-Plugin=" + Path::PathToUtf8(BuiltPlugin / Plugin.filename()));
	}
	if ((Editor.Platform == "Linux" || Editor.Platform == "LinuxArm64") &&
	    (!fs::is_regular_file(Engine / "Binaries/Linux/dump_syms") ||
	     !fs::is_regular_file(Engine / "Binaries/Linux/BreakpadSymbolEncoder")))
	{
		Arguments.emplace_back("-NoDumpSyms");
	}
	const int Code =
	    ToolProcess::RunTool(Editor.Dotnet, Arguments, Host, Editor.TimeoutSeconds, {}, Editor.CancellationFile);
	if (Code != 0)
	{
		throw std::runtime_error("SDK Editor build failed with exit code " + std::to_string(Code) + ": " +
		                         Path::PathToUtf8(Plugin));
	}

	if (GenerateResources)
	{
		const auto Binaries = Engine / "Binaries" / Editor.Platform;
		const auto Command = Editor.Platform == "Win64" ? Binaries / "UnrealEditor-Cmd.exe"
		                     : Editor.Platform == "Mac" ? Binaries / "UnrealEditor.app/Contents/MacOS/UnrealEditor"
		                                                : Binaries / "UnrealEditor";
		std::vector<std::string> Generate{
		    Path::PathToUtf8(Project),
		    "-run=ModAuthorResources",
		    "-unattended",
		    "-nullrhi",
		    "-nosound",
		    "-nop4",
		    "-nosplash",
		    "-stdout",
		    "-FullStdOutLogOutput",
		    "-ddc=InstalledNoZenLocalFallback",
		    "-abslog=" + Path::PathToUtf8(Host.parent_path().parent_path() / "author-resources.log")};
		if (Editor.Platform == "Mac")
		{
			Generate.insert(Generate.end(), {"-skipminspeccheck", "-buildmachine", "-notracethreading"});
		}
		const int ExitCode =
		    ToolProcess::RunTool(Command, Generate, Host, Editor.TimeoutSeconds, {}, Editor.CancellationFile);
		if (ExitCode != 0)
		{
			throw std::runtime_error("Could not generate author SDK resources (exit " + std::to_string(ExitCode) +
			                         ") for " + Path::PathToUtf8(Plugin));
		}
		for (const auto& Adapter : fs::directory_iterator(Adapters))
		{
			const auto Relative = fs::path("Resources/Authoring") / Adapter.path().filename() / "Generated";
			if (fs::is_directory(BuiltPlugin / Relative))
			{
				StageFiles::CopyTree(BuiltPlugin / Relative, Package / Relative);
			}
		}
	}
	StageFiles::CopyTree(BuiltPlugin / "Binaries", Package / "Binaries");
	for (const fs::directory_entry& Entry : fs::recursive_directory_iterator(BuiltPlugin / "Intermediate"))
	{
		if (Entry.is_symlink())
		{
			throw std::runtime_error("Unexpected symbolic link in SDK Editor build products.");
		}
		const fs::path Relative = Entry.path().lexically_relative(BuiltPlugin);
		const auto Extension = Relative.extension();
		if (Entry.is_regular_file() && (std::find(Relative.begin(), Relative.end(), "Inc") != Relative.end() ||
		                                Extension == ".lib" || Extension == ".a" || Extension == ".precompiled"))
		{
			StageFiles::CopyFile(Entry.path(), Package / Relative);
		}
	}
	const Json Version = JsonDocument::ReadJson(Engine / "Build" / "Build.version");
	const fs::path DescriptorPath = Package / Plugin.filename();
	Json Descriptor = JsonDocument::ReadJson(DescriptorPath);
	if (bEnableByDefault)
	{
		Descriptor["EnabledByDefault"] = true;
	}
	else
	{
		Descriptor.erase("EnabledByDefault");
	}
	Descriptor["Installed"] = true;
	Descriptor["EngineVersion"] = std::to_string(Version.at("MajorVersion").get<int>()) + "." +
	                              std::to_string(Version.at("MinorVersion").get<int>()) + ".0";
	File::WriteFileAtomically(DescriptorPath, Descriptor.dump(2) + "\n");
}

void EditorPackage::VerifyEditorModule(const EditorBuild& Editor, const fs::path& Package, const std::string& Module)
{
	const fs::path Binaries = Mod::BuildTool::Path::FileSystemPath(Package / "Binaries");
	if (!fs::is_directory(Binaries))
	{
		throw std::runtime_error("The SDK Editor build did not produce binaries.");
	}
	bool bFound = false;
	for (const fs::directory_entry& Entry : fs::recursive_directory_iterator(Binaries))
	{
		if (Entry.is_symlink())
		{
			throw std::runtime_error("Unexpected symbolic link in UE binaries.");
		}
		if (!Entry.is_regular_file() || Entry.path().extension() != ".modules")
		{
			continue;
		}
		const Json Modules = JsonDocument::ReadJson(Entry.path());
		if (!Modules.at("Modules").contains(Module))
		{
			continue;
		}
		if (bFound || Modules.at("BuildId") != Editor.BuildId)
		{
			throw std::runtime_error("Duplicate or incompatible UE Editor module: " + Module);
		}
		const std::string BinaryName = Modules.at("Modules").at(Module).get<std::string>();
		if (Mod::BuildTool::Path::PathFromUtf8(BinaryName).filename() != Mod::BuildTool::Path::PathFromUtf8(BinaryName))
		{
			throw std::runtime_error("UE module metadata contains a non-local binary name.");
		}
		const fs::path Binary = Entry.path().parent_path() / Mod::BuildTool::Path::PathFromUtf8(BinaryName);
		Mod::BuildTool::BinaryInspector::ValidateHostBinary(Binary, Editor.Platform, Editor.Architecture,
		                                                    "DynamicLibrary");
		bFound = true;
	}
	if (!bFound)
	{
		throw std::runtime_error("Missing successful UE Editor module metadata: " + Module);
	}
}

namespace
{
void CopyDevelopmentTools(const EditorBuild& Editor, const fs::path& Package)
{
	const fs::path Tool = Mod::BuildTool::Executable::ExecutablePath();
	const fs::path ToolDirectory = Package / "Binaries" / "ThirdParty" / "ModTool" / Editor.Platform;
	StageFiles::CopyFile(Tool, ToolDirectory / Mod::BuildTool::Executable::FileName("ModTool"));
	for (const char* Name : {"UnrealModFramework.LICENSE", "nlohmann.LICENSE.MIT", "Taskflow.LICENSE", "NOTICE.md"})
	{
		StageFiles::CopyFile(Tool.parent_path() / "Licenses" / Name, ToolDirectory / "Licenses" / Name);
	}
}
} // namespace

void EditorPackage::BuildDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Package)
{
	BuildProgress::ReportStage("BuildDevelopmentPlugin", "Building the standalone development editor plugin.");
	const auto Plugin = PluginSources::PrepareDevelopmentSource(Package, nullptr);
	BuildPlugin(Editor, Plugin, Work / "dh");
	VerifyEditorModule(Editor, Package, PluginSources::DevelopmentModuleName);
	CopyDevelopmentTools(Editor, Package);
}

void EditorPackage::BuildPreparedDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work,
                                                   const fs::path& Plugin, const fs::path& GamePlugin, bool bPortable)
{
	BuildProgress::ReportStage("BuildDevelopmentPlugin", "Building the SDK development editor plugin.");
	if (!GamePlugin.empty())
	{
		const auto Dependency = Work / "dh/Plugins" / GamePlugin.stem();
		auto Descriptor = JsonDocument::ReadJson(GamePlugin);
		Descriptor["Installed"] = false;
		Mod::BuildTool::File::WriteFileAtomically(Dependency / GamePlugin.filename(), Descriptor.dump(2) + '\n');
		StageFiles::CopyTree(GamePlugin.parent_path() / "Source", Dependency / "Source");
	}
	BuildPlugin(Editor, Plugin, Work / "dh");
	const auto Package = Plugin.parent_path();
	if (bPortable)
	{
		VerifyEditorModule(Editor, Package, PluginSources::ContentFormatModuleName);
	}
	VerifyEditorModule(Editor, Package, PluginSources::DevelopmentModuleName);
	CopyDevelopmentTools(Editor, Package);
}

EditorBuild EditorPackage::DescribeBuild(const SDKRequest& Request)
{
	const Json& EditorDocument = Request.Document.at("editor");
	return {.Dotnet = Request.Dotnet,
	        .AutomationTool = Request.AutomationTool,
	        .Platform = JsonDocument::Text(EditorDocument, "platform"),
	        .Architecture = JsonDocument::Text(EditorDocument, "architecture"),
	        .BuildId = JsonDocument::Text(EditorDocument, "buildId"),
	        .TimeoutSeconds = 1800,
	        .CancellationFile = Request.CancellationFile};
}

void EditorPackage::BuildPreparedSDKPlugin(const SDKRequest& Request, const EditorBuild& Editor, const fs::path& Work,
                                           const fs::path& Plugin)
{
	const bool bCurrent = Request.Publication != SDKPublication::Versioned;
	const bool bAuthor = Request.Publication == SDKPublication::AuthorRelease;
	const auto SDKPackage = Plugin.parent_path();
	BuildProgress::ReportStage("BuildSdkPlugin", "Building an author-Editor SDK with normal UHT and UBT.");
	BuildPlugin(Editor, Plugin, Work / "sh", bAuthor);
	VerifyEditorModule(Editor, SDKPackage, RuntimeModuleName);
	if (!Request.LifecycleArtifact.is_null())
	{
		VerifyEditorModule(Editor, SDKPackage, "ModEnv");
	}
	if (bCurrent)
	{
		if (!Request.HostContentArtifact.is_null())
		{
			VerifyEditorModule(Editor, SDKPackage, PluginSources::ContentFormatModuleName);
		}
		VerifyEditorModule(Editor, SDKPackage, PluginSources::DevelopmentModuleName);
		if (!bAuthor)
		{
			CopyDevelopmentTools(Editor, SDKPackage);
		}
		else
		{
			StageAuthorToolchains(Request.Authoring, Request.Project.parent_path(), SDKPackage);
		}
	}
}
} // namespace Mod::SDKTool
