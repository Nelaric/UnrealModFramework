// Copyright (c) 2026 Nelaric Contributors
#include "HostCompiler.h"

#include "Common/Hash/Hash.h"
#include "Execution/WorkflowPlan.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "HostBuild/Archive/ArchiveInspector.h"
#include "HostBuild/ArchiveBuild/ArchiveWitness.h"
#include "HostBuild/ArchiveBuild/BuildRecipe.h"
#include "HostBuild/ArchiveBuild/CompilerDependencies.h"
#include "Toolchain/CompilerDialect.h"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <syncstream>
#include <vector>

namespace Mod::BuildTool
{
namespace
{
void RequireSuccess(const Platform::ProcessResult& Result, std::string_view Recipe)
{
	if (Result.Reason != Platform::ProcessExit::Exited || Result.ExitCode != 0)
	{
		throw std::runtime_error(std::string(Recipe) + " failed with exit code " + std::to_string(Result.ExitCode) +
		                         ".");
	}
}
} // namespace

CompiledArchive HostCompiler::CompileArchive(const Request& Request, const fs::path& Work,
                                             const std::string& LinkWitness, fs::file_time_type Started)
{
	using namespace Mod::Tools;

	const auto& Compiler = Request.Context.at("compiler");
	const auto& Format = Compiler.at("responseFormat").get_ref<const std::string&>();
	const bool bSharedOutputs =
	    Platform::HasSharedCompilerOutputs(Compiler.at("arguments").get<std::vector<std::string>>(), Format);

	WorkflowPlan Plan;
	std::vector<ArtifactRef<fs::path>> Objects;
	std::vector<ArtifactRef<std::vector<fs::path>>> DependencyLists;
	std::vector<TaskId> ObjectTasks;
	Objects.reserve(Request.Sources.size());
	DependencyLists.reserve(Request.Sources.size());
	ObjectTasks.reserve(Request.Sources.size());
	for (std::size_t Index = 0; Index < Request.Sources.size(); ++Index)
	{
		const auto Base = Work / std::to_string(Index);
		auto Object = Base;
		Object += Request.Platform == "Win64" ? ".obj" : ".o";
		auto Dependencies = Base;
		Dependencies += ".deps";
		const auto Prepare = Plan.Add(
		    [&, Base, Index, Object, Dependencies]
		    {
			    const auto& Source = Request.Sources[Index];
			    auto CompilerSource = Source;
			    std::vector<std::string> LeadingArguments;
			    if (Platform::RequiresShortSourcePath(Source, Format))
			    {
				    CompilerSource = Base;
				    CompilerSource += Source.extension();
				    const auto Bytes = File::ReadFile(Source);
				    if (Hash::HashBytes(Bytes) != Request.Inputs.at(Source))
				    {
					    throw std::runtime_error("InputsChanged: generated source changed before staging: " +
					                             Path::PathToUtf8(Source));
				    }
				    File::WriteFileAtomically(CompilerSource, Bytes);
				    LeadingArguments.push_back("/I" + Path::PathToUtf8(Source.parent_path()));
			    }
			    auto Response = Base;
			    Response += ".rsp";
			    return BuildRecipe::PrepareRecipe(Request, "compiler", Response,
			                                      {{"{source}", Path::PathToUtf8(CompilerSource)},
			                                       {"{object}", Path::PathToUtf8(Object)},
			                                       {"{dependencies}", Path::PathToUtf8(Dependencies)}},
			                                      {}, LinkWitness, LeadingArguments);
		    });
		// Serialize compilers only when the recipe declares a shared output. Response
		// files and dependency reads remain local to each source.
		std::vector<TaskId> Prerequisites{Prepare.Producer()};
		if (bSharedOutputs && !Objects.empty())
		{
			Prerequisites.push_back(Objects.back().Producer());
		}
		const auto Compile = Plan.AddProcess(
		    [&, Index, Prepare]
		    {
			    std::osyncstream(std::cerr)
			        << "ModBuildTool: compiling " << Path::PathToUtf8(Request.Sources[Index]) << '\n';
			    return Prepare.Get();
		    },
		    std::move(Prerequisites), TaskResource::NativeCompiler);
		Objects.push_back(Plan.Add(
		    [Compile, Object]
		    {
			    RequireSuccess(Compile.Get(), "compiler");
			    if (!fs::is_regular_file(Path::FileSystemPath(Object)))
			    {
				    throw std::runtime_error("Compiler did not produce its declared object file.");
			    }
			    return Object;
		    },
		    {Compile.Producer()}));
		ObjectTasks.push_back(Objects.back().Producer());
		DependencyLists.push_back(Plan.Add(
		    [&, Dependencies]
		    {
			    auto Includes = CompilerDependencies::ReadCompilerDependencies(Request, Dependencies);
			    for (const auto& Include : Includes)
			    {
				    if (fs::last_write_time(Include) > Started)
				    {
					    throw std::runtime_error("InputsChanged: a compiler dependency changed during the build.");
				    }
			    }
			    return Includes;
		    },
		    {Objects.back().Producer()}));
	}
	const fs::path Archive = Work / Request.Library.filename();
	const auto PrepareArchive = Plan.Add(
	    [&]
	    {
		    std::vector<fs::path> Paths;
		    Paths.reserve(Objects.size());
		    for (const auto& Object : Objects)
		    {
			    Paths.push_back(Object.Get());
		    }
		    return BuildRecipe::PrepareRecipe(Request, "archiver", Work / "archive.rsp",
		                                      {{"{output}", Path::PathToUtf8(Archive)}}, Paths);
	    },
	    std::move(ObjectTasks));
	const auto ArchiveProcess = Plan.AddProcess([PrepareArchive] { return PrepareArchive.Get(); },
	                                            {PrepareArchive.Producer()}, TaskResource::NativeCompiler);
	Plan.Add(
	    [&]
	    {
		    RequireSuccess(ArchiveProcess.Get(), "archiver");
		    ArchiveInspector::ValidateHostArchive(Archive, Request.Platform, Request.Architecture,
		                                          ArchiveWitness::ArchiveSymbols(Request, LinkWitness));
		    return true;
	    },
	    {ArchiveProcess.Producer()});
	Plan.Run();

	CompiledArchive Result{Archive, {}};
	for (const auto& Includes : DependencyLists)
	{
		Result.Dependencies.insert(Includes.Get().begin(), Includes.Get().end());
	}
	return Result;
}
} // namespace Mod::BuildTool
