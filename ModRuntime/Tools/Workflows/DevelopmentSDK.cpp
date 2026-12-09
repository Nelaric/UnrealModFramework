// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentSDK.h"

#include "Common/Files/EditorSDKPaths.h"
#include "Common/Hash/Hash.h"
#include "EditorSDKTask.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "HostBuild/Unreal/UEHookBuild.h"
#include "HostBuild/Unreal/UEProjectBuild.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/SDKBuild.h"
#include "SDK/Manifest/JsonDocument.h"

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace Mod::SDKTool
{
using namespace Mod::BuildTool;

namespace
{
fs::path ResolveProject(const fs::path& Project)
{
	const auto Host = fs::canonical(Path::FileSystemPath(Project));
	if (Host.extension() != ".uproject" || !fs::is_regular_file(Path::FileSystemPath(Host)))
	{
		throw std::runtime_error("Choose the project's .uproject file for the development SDK.");
	}
	return Host;
}

struct GameRuntimeBuild
{
	fs::path Engine;
	fs::path Workspace;
};

struct SDKRequirements
{
	fs::path Producer;
	fs::path PublicationRoot;
	Json Profiles;
	SDKPublication Publication;
	std::optional<GameRuntimeBuild> Game;
	fs::path CancellationFile;
};

class SDKWorkflow
{
public:
	virtual ~SDKWorkflow() = default;

	Json Build() const
	{
		auto Inputs = DescribeRequirements();
		SDKBuild Builder(Inputs.Producer, Inputs.PublicationRoot, std::move(Inputs.Profiles), Inputs.Publication);
		Json Game;
		std::function<Json(const fs::path&, const Json&)> VerifyGame;
		if (Inputs.Game)
		{
			VerifyGame = [&](const fs::path& Plugin, const Json&)
			{
				BuildProgress::ReportStage("BuildGameRuntime",
				                           "Installing the generated SDK Runtime in an isolated Game.");
				UEHookTarget Target;
				Target.Project = Inputs.Producer;
				Target.Engine = Inputs.Game->Engine;
				Game = UEProjectBuild::BuildDevelopment(Target, Inputs.Game->Workspace / "r", Plugin);
				return Game;
			};
		}
		std::function<void()> BeforePublish;
		if (!Inputs.CancellationFile.empty())
		{
			BeforePublish = [&]
			{
				if (fs::exists(Inputs.CancellationFile))
				{
					throw std::runtime_error("The Editor SDK task was cancelled.");
				}
			};
		}
		auto Result = Builder.Build(VerifyGame, BeforePublish, Inputs.CancellationFile);
		if (Inputs.Game)
		{
			Result["workspace"] = Path::PathToUtf8(Inputs.Game->Workspace);
			Result["gameProject"] = Game.at("project");
			Result["gameLinkReceipt"] = Game.at("linkReceipt");
		}
		return Result;
	}

private:
	virtual SDKRequirements DescribeRequirements() const = 0;
};

class ExistingArtifactsSDKWorkflow final : public SDKWorkflow
{
public:
	explicit ExistingArtifactsSDKWorkflow(fs::path Directory) : Directory(std::move(Directory))
	{
	}

private:
	SDKRequirements DescribeRequirements() const override
	{
		return {Directory, {}, {}, SDKPublication::Versioned, std::nullopt, {}};
	}

	fs::path Directory;
};

class AuthorSDKWorkflow final : public SDKWorkflow
{
public:
	AuthorSDKWorkflow(fs::path Project, fs::path Engine) : Project(std::move(Project)), Engine(std::move(Engine))
	{
	}

private:
	SDKRequirements DescribeRequirements() const override
	{
		BuildProgress::ReportStage("GenerateContracts",
		                           "Exporting SDK contracts from " + Path::PathToUtf8(Project) + ".");
		auto Profiles = EditorSDKTask::PrepareAuthorContracts(Project, Engine);
		return {Project, {}, std::move(Profiles), SDKPublication::AuthorRelease, std::nullopt, {}};
	}

	fs::path Project;
	fs::path Engine;
};

class DevelopmentSDKWorkflow final : public SDKWorkflow
{
public:
	DevelopmentSDKWorkflow(fs::path Project, fs::path Engine) : Project(std::move(Project)), Engine(std::move(Engine))
	{
	}

private:
	SDKRequirements DescribeRequirements() const override
	{
		const auto Local =
		    fs::temp_directory_path() /
		    ("umf-" + Hash::HashBytes(Path::PathToUtf8(Project) + '\n' + Path::PathToUtf8(Engine)).substr(0, 12));
		BuildProgress::ReportStage("BuildHost", "Discovering and building the native Development Editor and Game.");
		UEHookTarget Target;
		Target.Engine = Engine;
		Target.Project = Project;
		auto Profiles = UEProjectBuild::BuildDevelopment(Target, Local / "p", {});
		auto Producer = Path::PathFromUtf8(JsonDocument::Text(Profiles, "project"));
		return {std::move(Producer),
		        Tools::EditorSDKPaths::OutputDirectory(Project),
		        std::move(Profiles),
		        SDKPublication::Versioned,
		        GameRuntimeBuild{Engine, Local},
		        {}};
	}

	fs::path Project;
	fs::path Engine;
};

class EditorContractSDKWorkflow final : public SDKWorkflow
{
public:
	EditorContractSDKWorkflow(fs::path TaskFile, fs::path Project, Json Profiles)
	    : TaskFile(std::move(TaskFile)), Project(std::move(Project)), Profiles(std::move(Profiles))
	{
	}

private:
	SDKRequirements DescribeRequirements() const override
	{
		const auto CancellationFile = TaskFile.parent_path() / "Cancel";
		if (fs::exists(CancellationFile))
		{
			throw std::runtime_error("The Editor SDK task was cancelled.");
		}
		EditorSDKTask::ValidatePublishInputs(TaskFile);
		return {Project, {}, Profiles, SDKPublication::Current, std::nullopt, CancellationFile};
	}

	fs::path TaskFile;
	fs::path Project;
	Json Profiles;
};
} // namespace

Json DevelopmentSDK::BuildExisting(const fs::path& Directory)
{
	return ExistingArtifactsSDKWorkflow(Directory).Build();
}

Json DevelopmentSDK::Build(const fs::path& Project, const fs::path& Engine)
{
	const auto Host = ResolveProject(Project);
	const auto Installation = fs::canonical(Path::FileSystemPath(Engine));
	const auto StateRoot = Tools::EditorSDKPaths::StateDirectory(Host);
	const BuildLock ProjectTask(StateRoot / ".interactive");
	const BuildLock Lock(StateRoot / ".build");
	auto Result = DevelopmentSDKWorkflow(Host, Installation).Build();
	File::WriteFileAtomically(StateRoot / "Result.json", Result.dump(2) + '\n');
	return Result;
}

Json DevelopmentSDK::BuildAuthor(const fs::path& Project, const fs::path& Engine)
{
	const auto Host = ResolveProject(Project);
	const auto Installation = fs::canonical(Path::FileSystemPath(Engine));
	const auto StateRoot = Tools::EditorSDKPaths::StateDirectory(Host);
	const BuildLock ProjectTask(StateRoot / ".interactive");
	const BuildLock Lock(StateRoot / ".build");
	auto Result = AuthorSDKWorkflow(Host, Installation).Build();
	Result["authorPlugin"] = Result.at("bundle");
	File::WriteFileAtomically(StateRoot / "AuthorResult.json", Result.dump(2) + '\n');
	return Result;
}

Json DevelopmentSDK::BuildFromEditor(const fs::path& TaskFile)
{
	const BuildLock Claim(TaskFile.parent_path() / "SdkBuild");
	const auto State = JsonDocument::ReadJson(TaskFile);
	JsonDocument::RequireFormat(State, "UMF.EditorSdkTask", {1});
	if (State.at("stage") != "BuildingSDK")
	{
		throw std::runtime_error("The Editor task is not awaiting an SDK build.");
	}
	const auto Started = TaskFile.parent_path() / "SdkStarted";
	if (fs::exists(Started))
	{
		throw std::runtime_error("The SDK part of this Editor task has already started.");
	}
	File::WriteFileAtomically(Started, "");
	const auto Project = fs::canonical(Path::PathFromUtf8(JsonDocument::Text(State, "project")));
	const auto StateRoot = Tools::EditorSDKPaths::StateDirectory(Project);
	const BuildLock Lock(StateRoot / ".build");
	auto Result = EditorContractSDKWorkflow(TaskFile, Project, State.at("sdkProfile")).Build();
	Result["taskId"] = State.at("taskId");
	File::WriteFileAtomically(StateRoot / "Result.json", Result.dump(2) + '\n');
	return Result;
}
} // namespace Mod::SDKTool
