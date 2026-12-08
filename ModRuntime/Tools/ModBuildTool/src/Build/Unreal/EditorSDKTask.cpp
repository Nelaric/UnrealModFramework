// Copyright (c) 2026 Nelaric Contributors
#include "EditorSDKTask.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/EditorSDKPaths.h"
#include "Common/Files/Executable.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Process/BuildProgress.h"
#include "Common/Process/Process.h"
#include "Common/Process/ProcessEnvironment.h"
#include "Common/Process/UnrealHost.h"
#include "ModBuildTool/src/Build/ContextDocument.h"
#include "ModBuildTool/src/Build/Unreal/EditorBuildState.h"
#include "ModBuildTool/src/Build/Unreal/EditorProcess.h"
#include "ModBuildTool/src/Build/Unreal/MetadataBundle.h"
#include "ModBuildTool/src/Build/Unreal/UEHookBuild.h"
#include "ModBuildTool/src/Build/Unreal/UEHostRules.h"
#include "ModBuildTool/src/Build/Unreal/UEInvocation.h"
#include "ModBuildTool/src/Build/Unreal/UEProjectBuild.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#include <Windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace Mod::BuildTool
{
namespace
{
using namespace std::chrono_literals;

fs::path FieldPath(const Json& Document, const char* Key)
{
	return Path::PathFromUtf8(ContextDocument::Text(Document, Key));
}

class Task
{
public:
	explicit Task(const fs::path& Path)
	    : File(fs::canonical(BuildTool::Path::FileSystemPath(Path))), Directory(File.parent_path()),
	      State(ContextDocument::ReadJson(File)),
	      Target{.Engine = UEInvocation::EngineDirectory(FieldPath(State, "engine")),
	             .Project = fs::canonical(BuildTool::Path::FileSystemPath(FieldPath(State, "project"))),
	             .Target = ContextDocument::Text(State, "target"),
	             .Platform = ContextDocument::Text(State, "platform"),
	             .Configuration = ContextDocument::Text(State, "configuration"),
	             .Architecture = ContextDocument::Text(State, "architecture"),
	             .Mode = {},
	             .Metadata = Directory / "Metadata",
	             .SourceCommit = {},
	             .EngineCommit = {},
	             .bLocalMetadata = true}
	{
		ContextDocument::RequireFormat(State, "UMF.EditorSdkTask");
		const auto Id = ContextDocument::Text(State, "taskId");
		const auto Canonical = [](const fs::path& Candidate)
		{ return fs::weakly_canonical(BuildTool::Path::FileSystemPath(Candidate)); };
		if (Id.size() != 32 || Id.find_first_not_of("0123456789abcdef") != Id.npos)
		{
			throw std::runtime_error("Invalid Editor SDK task ID.");
		}
		const auto Relative = fs::path("Tasks") / Id / "Task.json";
		const auto LegacyOutput = Tools::EditorSDKPaths::LegacyOutputDirectory(Target.Project);
		const bool bCurrentTask = File == Canonical(Tools::EditorSDKPaths::StateDirectory(Target.Project) / Relative);
		const bool bLegacyTask =
		    File == Canonical(LegacyOutput / Relative) ||
		    File == Canonical(Tools::EditorSDKPaths::LegacyStateDirectory(Target.Project) / Relative);
		const auto Output = bCurrentTask ? Tools::EditorSDKPaths::OutputDirectory(Target.Project) : LegacyOutput;
		if ((!bCurrentTask && !bLegacyTask) || Canonical(Output) != Canonical(FieldPath(State, "outputDirectory")) ||
		    (Target.Architecture != "x64" && Target.Architecture != "arm64") ||
		    (Target.Platform != "Win64" && Target.Platform != "Mac" && Target.Platform != "Linux" &&
		     Target.Platform != "LinuxArm64") ||
		    (Target.Configuration != "Development" && Target.Configuration != "DebugGame" &&
		     Target.Configuration != "Debug"))
		{
			throw std::runtime_error("Invalid Editor SDK task identity or target.");
		}
	}

	void Stage(const char* Name)
	{
		State["stage"] = Name;
		BuildTool::File::WriteFileAtomically(File, State.dump(2) + '\n');
	}

	void CheckCancelled() const
	{
		if (fs::is_regular_file(Directory / "Cancel"))
		{
			throw std::runtime_error("The Editor SDK task was cancelled.");
		}
		if (fs::is_regular_file(Directory / "Error.json"))
		{
			const auto Failure = ContextDocument::ReadJson(Directory / "Error.json");
			throw std::runtime_error(ContextDocument::Text(Failure, "error"));
		}
	}

	Json Await(const fs::path& Response, const EditorProcess& Editor, std::chrono::minutes Timeout) const
	{
		const auto End = std::chrono::steady_clock::now() + Timeout;
		while (std::chrono::steady_clock::now() < End)
		{
			CheckCancelled();
			if (!Editor.IsRunning())
			{
				throw std::runtime_error("The Editor exited before completing " +
				                         ContextDocument::Text(State, "stage") + ".");
			}
			if (fs::is_regular_file(Directory / Response))
			{
				return ContextDocument::ReadJson(Directory / Response);
			}
			std::this_thread::sleep_for(200ms);
		}
		throw std::runtime_error("Timed out waiting for the Editor during " + ContextDocument::Text(State, "stage") +
		                         ".");
	}

	bool CheckLoaded(const EditorProcess& Editor, std::uint32_t Pid) const
	{
		const auto Loaded = Await("Loaded-" + std::to_string(Pid) + ".json", Editor, 10min);
		if (Loaded.at("matches").get<bool>())
		{
			return true;
		}
		std::cerr << ContextDocument::Text(Loaded, "reason") << '\n';
		return false;
	}

	fs::path File;
	fs::path Directory;
	Json State;
	UEHookTarget Target;
	Tools::BuildProgress Progress{"ModBuildTool", 4};
};

Json ReadSDKSettings(const UEHookTarget& Target)
{
	const auto Settings = Target.Project.parent_path() / "Config/ModSDK.json";
	return fs::is_regular_file(Path::FileSystemPath(Settings)) ? ContextDocument::ReadJson(Settings) : Json();
}

void OpenLog(const fs::path& Path)
{
#ifdef _WIN32
	FILE* Log = nullptr;
	if (_wfreopen_s(&Log, L"NUL", L"w", stderr) != 0)
	{
		throw std::runtime_error("Cannot initialize Editor SDK diagnostics.");
	}
	const HANDLE File = CreateFileW(Path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		throw std::runtime_error("Cannot create the Editor SDK task log.");
	}
	const int Descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(File), _O_WRONLY | _O_BINARY);
	if (Descriptor < 0)
	{
		CloseHandle(File);
		throw std::runtime_error("Cannot attach the Editor SDK task log.");
	}
	const bool bRedirected = _dup2(Descriptor, _fileno(stderr)) == 0;
	_close(Descriptor);
	if (!bRedirected || !SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr)))))
#else
	if (std::freopen(Path.c_str(), "w", stderr) == nullptr)
#endif
	{
		throw std::runtime_error("Cannot open the Editor SDK task log.");
	}
}

void Restart(Task& Build, const EditorProcess& Previous, const fs::path& Executable, bool bUpdate)
{
	if (Build.State.at("hostUpdates") != 0 || Build.State.at("editorRestarts") != 0)
	{
		throw std::runtime_error("The SDK task has already used its one Editor restart.");
	}
	Tools::BuildProgress Progress("ModBuildTool", bUpdate ? 3 : 2);
	Progress.Advance("Wait for confirmation and close the Editor");
	const auto Consent = Build.Await("Consent.json", Previous, 30min);
	if (Consent.at("accepted") != true)
	{
		File::WriteFileAtomically(Build.Directory / "Cancel", "");
		Build.CheckCancelled();
	}
	Build.Stage("WaitingForEditorExit");
	const auto ExitDeadline = std::chrono::steady_clock::now() + 3min;
	while (Previous.IsRunning() && std::chrono::steady_clock::now() < ExitDeadline)
	{
		Build.CheckCancelled();
		std::this_thread::sleep_for(200ms);
	}
	if (Previous.IsRunning())
	{
		throw std::runtime_error("The host Editor did not close. Its binaries were left in use.");
	}
	Build.CheckCancelled();
	EditorProcess::RequireAvailable(Executable, Build.State.at("modules"));
	if (bUpdate)
	{
		Progress.Advance("Build the Editor target incrementally");
		Build.State["hostUpdates"] = 1;
		Build.Stage("UpdatingHost");
		const BuildLock Host(Build.Target.Project.parent_path() / "Intermediate/ModTools/HostProject");
		const bool bHasNativeExports = UEHostRules::Prepare(Build.Target.Project);
		EditorBuildState::Capture(Build.Target);
		UEHookBuild::RefreshEditor(Build.Target, bHasNativeExports);
		EditorBuildState::Record(Build.Target);
	}
	const auto Updated = EditorBuildState::Validate(Build.Target);
	Build.State["modules"] = Updated.at("modules");
	Build.State["buildId"] = Updated.at("buildId");
	const auto Launch = FieldPath(Updated, "launch");
	EditorProcess::RequireAvailable(Launch, Updated.at("modules"));
	Progress.Advance("Restart the Editor and wait for its loaded modules");
	Build.State["editorRestarts"] = 1;
	Build.Stage("RestartingEditor");
	Build.State["editorExecutable"] = Path::PathToUtf8(Launch);
	Build.State["editorPid"] =
	    EditorProcess::Launch(Launch, Build.Target.Project, Build.Target.Configuration, Build.Directory,
	                          Build.State.value("editorFlags", std::vector<std::string>{}));
	Build.Stage("WaitingForEditorReady");
}

// Contract generation uses the regular UHT output paths. Keep the files that
// describe the loaded Editor, including host wrappers that UHT may clean up.
class EditorUHTFiles
{
public:
	explicit EditorUHTFiles(const Json& UHT)
	{
		for (const auto& [Name, Digest] : UHT.items())
		{
			const auto File = Path::PathFromUtf8(Name);
			if (File.extension() == ".uhtmanifest")
			{
				Save(File);
				Save(fs::path(File).replace_extension(".deps"));
				Save(fs::path(File).replace_extension(".uhtpath"));
				SaveHostWrappers(File);
			}
			else if (Name.ends_with(".generated.h") || Name.ends_with(".gen.cpp"))
			{
				Save(File);
			}
		}
	}

	void GenerateContract(const UEHookTarget& Target, const fs::path& Root) const
	{
		try
		{
			UEHookBuild::GenerateContract(Target, Root);
		}
		catch (...)
		{
			Restore();
			throw;
		}
		Restore();
	}

private:
	void Restore() const
	{
		for (const auto& [Path, Saved] : Files)
		{
			const auto Native = BuildTool::Path::FileSystemPath(Path);
			if (!fs::is_regular_file(Native) || File::ReadFile(Path) != Saved.Bytes)
			{
				File::WriteFileAtomically(Path, Saved.Bytes);
			}
			fs::last_write_time(Native, Saved.Time);
		}
	}

	void SaveHostWrappers(const fs::path& Manifest)
	{
		const auto Document = ContextDocument::ReadJson(Manifest);
		for (const auto& Module : Document.at("Modules"))
		{
			const auto Output = Path::FileSystemPath(FieldPath(Module, "OutputDirectory"));
			if (!fs::is_directory(Output))
			{
				continue;
			}
			for (const auto& Entry : fs::directory_iterator(Output))
			{
				if (Path::PathToUtf8(Entry.path().filename()).ends_with(".umfhost.cpp"))
				{
					Save(Entry.path());
				}
			}
		}
	}

	void Save(const fs::path& Path)
	{
		if (fs::is_regular_file(BuildTool::Path::FileSystemPath(Path)))
		{
			Files.emplace(Path,
			              Image{File::ReadFile(Path), fs::last_write_time(BuildTool::Path::FileSystemPath(Path))});
		}
	}
	struct Image
	{
		std::string Bytes;
		fs::file_time_type Time;
	};
	std::map<fs::path, Image> Files;
};

Json SDKProfile(const UEHookTarget& Editor, const UEHookTarget& Game, const fs::path& Root)
{
	return {{"contractRoot", Path::PathToUtf8(Root)},      {"editor", Editor.Target},
	        {"editorConfiguration", Editor.Configuration}, {"game", Game.Target},
	        {"configuration", Game.Configuration},         {"platform", Editor.Platform},
	        {"architecture", Editor.Architecture}};
}

void GenerateAndBuild(Task& Build, const EditorProcess& Editor)
{
	if (ReadSDKSettings(Build.Target) != Build.State.at("sdkSettings"))
	{
		throw std::runtime_error("Config/ModSDK.json changed after the Editor SDK task started.");
	}
	const auto Types = MetadataBundle::QueryTargets(Build.Target, Build.Directory / "Targets.json", true);
	if (Types.value(Build.Target.Target, "") != "Editor")
	{
		throw std::runtime_error("UBT does not resolve the running project's Editor target.");
	}
	Build.Progress.Advance("Save Editor assets and extract export metadata");
	Build.Stage("PreparingMetadata");
	Build.Await("AssetsSaved.json", Editor, 30min);
	(void)EditorBuildState::Validate(Build.Target);
	const auto Before = MetadataBundle::EditorInputs(Build.Target, Build.Directory / "ExportScope.json");
	Build.Stage("ExtractingMetadata");
	Build.Await("ExportsReady.json", Editor, 30min);
	(void)EditorBuildState::Validate(Build.Target);
	MetadataBundle::ImportEditorExports(Build.Target, Build.Directory, Types, Before);
	Build.CheckCancelled();

	auto Game = Build.Target;
	const auto Defaults = MetadataBundle::QueryTargets(Build.Target, Build.Directory / "DefaultTargets.json", false);
	Game.Target = UEProjectBuild::ChooseTarget(Defaults, "Game", Path::PathToUtf8(Game.Project.stem()));
	Game.Configuration = "Development";
	const auto Root = Build.Target.Project.parent_path() / "Intermediate/ModTools/SDKContracts";
	Build.Progress.Advance("Generate Editor and Game SDK contracts");
	Build.Stage("GeneratingContract");
	{
		const BuildLock Host(Build.Target.Project.parent_path() / "Intermediate/ModTools/HostProject");
		const EditorUHTFiles UHT(EditorBuildState::Validate(Build.Target).at("uht"));
		UHT.GenerateContract(Build.Target, Root);
		Build.CheckCancelled();
		UHT.GenerateContract(Game, Root);
	}
	Build.CheckCancelled();
	Build.State["sdkProfile"] = SDKProfile(Build.Target, Game, Root);
	Build.Progress.Advance("Build and verify the SDK and its authoring plugins");
	Build.Stage("BuildingSDK");
	const auto MDT = FieldPath(Build.State, "sdkTool");
	if (Process::RunProcess(MDT, {"build-development-from-contract", "--task", Path::PathToUtf8(Build.File)},
	                        Build.Target.Project.parent_path(), ProcessEnvironment::CaptureEnvironment(),
	                        Build.Directory / "SDKResult.json") != 0)
	{
		throw std::runtime_error("ModSDKTool could not complete the SDK build and publication. See the task log.");
	}
	Build.State["result"] = ContextDocument::ReadJson(Build.Directory / "SDKResult.json");
	Build.Stage("Completed");
}
} // namespace

Json EditorSDKTask::PrepareAuthorContracts(const fs::path& Project, const fs::path& Engine)
{
	const auto HostProject = fs::canonical(Path::FileSystemPath(Project));
	const auto Directory = Tools::EditorSDKPaths::StateDirectory(HostProject) / "Author";
	const auto ModTools = HostProject.parent_path() / "Intermediate/ModTools";
	const BuildLock Host(ModTools / "HostProject");
	fs::create_directories(Path::FileSystemPath(Directory));
	auto Editor = UEHookTarget{.Engine = UEInvocation::EngineDirectory(Engine),
	                           .Project = HostProject,
	                           .Target = {},
	                           .Platform = Tools::UnrealHost::Platform,
	                           .Configuration = "Development",
	                           .Architecture = Tools::UnrealHost::Architecture,
	                           .Mode = {},
	                           .Metadata = Directory / "Metadata",
	                           .SourceCommit = {},
	                           .EngineCommit = {},
	                           .bLocalMetadata = true};
	const auto Types = MetadataBundle::QueryTargets(Editor, Directory / "Targets.json", false);
	const auto ProjectName = Path::PathToUtf8(HostProject.stem());
	Editor.Target = UEProjectBuild::ChooseTarget(Types, "Editor", ProjectName + "Editor");
	auto Game = Editor;
	Game.Target = UEProjectBuild::ChooseTarget(Types, "Game", ProjectName);
	MetadataBundle::Prepare(Editor, MetadataBundle::EPhase::ExistingEditor);
	const auto Root = ModTools / "SDKContracts";
	auto Outputs = EditorBuildState::UHTOutputs(Editor);
	Outputs.update(EditorBuildState::UHTOutputs(Game));
	const EditorUHTFiles UHT(Outputs);
	UHT.GenerateContract(Editor, Root);
	UHT.GenerateContract(Game, Root);
	return SDKProfile(Editor, Game, Root);
}

void EditorSDKTask::Run(const fs::path& File)
{
	Task Build(File);
	const BuildLock Claim(Build.File);
	Build.State = ContextDocument::ReadJson(Build.File);
	if (Build.State.at("stage") != "Pending" || Build.State.at("hostUpdates") != 0 ||
	    Build.State.at("editorRestarts") != 0)
	{
		throw std::runtime_error("This SDK task has already been claimed.");
	}
	try
	{
		OpenLog(Build.Directory / "Build.log");
		const BuildLock ProjectTask(Tools::EditorSDKPaths::StateDirectory(Build.Target.Project) / ".interactive");
		Build.State["engineIdentity"] = EditorBuildState::EngineIdentity(Build.Target.Engine);
		Build.State["sdkSettings"] = ReadSDKSettings(Build.Target);
#ifdef _WIN32
		Build.State["coordinatorPid"] = GetCurrentProcessId();
#else
		Build.State["coordinatorPid"] = getpid();
#endif
		Build.Progress.Advance("Verify the Editor build and its loaded modules");
		Build.Stage("CheckingHost");
		const auto Pid = Build.State.at("editorPid").get<std::uint32_t>();
		const auto Executable = FieldPath(Build.State, "editorExecutable");
		const EditorProcess Editor(Pid, Executable);
		bool bUpdate = false;
		Json Disk;
		try
		{
			Disk = EditorBuildState::Validate(Build.Target);
		}
		catch (const std::exception& Error)
		{
			bUpdate = true;
			Build.State["hostState"] = EditorBuildState::HasEvidence(Build.Target) ? "NeedsBuild" : "Unknown";
			Build.State["reason"] = Error.what();
			std::cerr << "Host validation: " << Error.what() << '\n';
		}
		if (!bUpdate)
		{
			Build.State["modules"] = Disk.at("modules");
			Build.State["buildId"] = Disk.at("buildId");
			Build.Stage("CheckingLoadedModules");
			if (Build.CheckLoaded(Editor, Pid))
			{
				Build.State["hostState"] = "UpToDate";
				GenerateAndBuild(Build, Editor);
				return;
			}
			Build.State["hostState"] = "NeedsRestart";
			Build.State["reason"] = "The running Editor does not match the validated disk modules.";
		}
		if (bUpdate)
		{
			const auto Types = MetadataBundle::QueryTargets(Build.Target, Build.Directory / "UpdateTargets.json", true);
			if (Types.value(Build.Target.Target, "") != "Editor")
			{
				throw std::runtime_error(
				    "UBT cannot identify the Editor target for this process. No update was started.");
			}
		}
		Build.Stage("AwaitingConfirmation");
		Restart(Build, Editor, Executable, bUpdate);
		const auto RestartedPid = Build.State.at("editorPid").get<std::uint32_t>();
		const EditorProcess Restarted(RestartedPid, FieldPath(Build.State, "editorExecutable"));
		if (!Build.CheckLoaded(Restarted, RestartedPid))
		{
			throw std::runtime_error("The restarted Editor cannot verify its loaded host modules.");
		}
		Build.State["hostState"] = "UpToDate";
		GenerateAndBuild(Build, Restarted);
	}
	catch (const std::exception& Error)
	{
		Build.State["error"] = Error.what();
		std::cerr << Error.what() << '\n';
		Build.Stage(fs::is_regular_file(Build.Directory / "Cancel") ? "Cancelled" : "Failed");
		throw;
	}
}

void EditorSDKTask::ValidatePublishInputs(const fs::path& File)
{
	const Task Build(File);
	Build.CheckCancelled();
	if (Build.State.at("stage") != "BuildingSDK" ||
	    Build.State.at("engineIdentity") != EditorBuildState::EngineIdentity(Build.Target.Engine) ||
	    Build.State.at("sdkSettings") != ReadSDKSettings(Build.Target))
	{
		throw std::runtime_error("The Editor SDK task or engine changed before publication.");
	}
	(void)EditorBuildState::Validate(Build.Target);
	MetadataBundle::Validate(Build.Target);
	auto Game = Build.Target;
	const auto& Profile = Build.State.at("sdkProfile");
	Game.Target = ContextDocument::Text(Profile, "game");
	Game.Configuration = ContextDocument::Text(Profile, "configuration");
	MetadataBundle::Validate(Game);
}
} // namespace Mod::BuildTool
