// Copyright (c) 2026 Nelaric Contributors
#include "UEHostRules.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "Host/Process/ProcessEnvironment.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"

#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
bool IsManagedDriver(const fs::path& Project)
{
	const auto Environment = ProcessEnvironment::CaptureEnvironment();
	for (const auto* Name : {"UMF_MBT_ACTION_EXPORT", "UMF_UE_NATIVE_BUILD"})
	{
		if (const auto Driver = Environment.find(Name); Driver != Environment.end())
		{
			std::error_code Error;
			if (fs::equivalent(Path::FileSystemPath(Project), Path::FileSystemPath(Path::PathFromUtf8(Driver->second)),
			                   Error))
			{
				return true;
			}
		}
	}
	return false;
}

void CopySources(const fs::path& Source, const fs::path& Copy, const fs::path& Generated,
                 const std::map<fs::path, Json>& Rewrites)
{
	std::set<fs::path> Expected;
	for (const auto& Entry : fs::recursive_directory_iterator(Path::FileSystemPath(Source)))
	{
		if (!Entry.is_regular_file())
		{
			continue;
		}
		const auto Relative = Entry.path().lexically_relative(Path::FileSystemPath(Source));
		if (Path::PathToUtf8(Relative.filename()).ends_with(".Build.cs"))
		{
			continue;
		}
		const auto Destination = Path::ResolveGeneratedPath(Copy, Path::PathToUtf8(Relative));
		const auto Original = fs::canonical(Entry.path());
		auto Contents = File::ReadFile(Original);
		if (const auto Hook = Rewrites.find(Original);
		    Hook != Rewrites.end() && Hash::HashBytes(Contents) == ContextDocument::Text(Hook->second, "sourceHash"))
		{
			Contents =
			    File::ReadFile(Path::ResolveGeneratedPath(Generated, ContextDocument::Text(Hook->second, "generated")));
			if (Hash::HashBytes(Contents) != ContextDocument::Text(Hook->second, "generatedHash"))
			{
				throw std::runtime_error("ModFramework Hook source copy changed after generation: " +
				                         Path::PathToUtf8(Original));
			}
		}
		Expected.insert(Relative);
		if (!fs::is_regular_file(Path::FileSystemPath(Destination)) || File::ReadFile(Destination) != Contents)
		{
			File::WriteFileAtomically(Destination, Contents);
		}
	}
	for (const auto& Entry : fs::recursive_directory_iterator(Path::FileSystemPath(Copy)))
	{
		const auto Relative = Entry.path().lexically_relative(Path::FileSystemPath(Copy));
		if (Entry.is_regular_file() && !Expected.contains(Relative))
		{
			fs::remove(Entry.path());
		}
	}
}

} // namespace

void UEHostRules::StageSources(const fs::path& Project, std::string_view Target, std::string_view Platform,
                               std::string_view Configuration)
{
	if (IsManagedDriver(Project))
	{
		return;
	}
	for (const auto Part : {Target, Platform, Configuration})
	{
		ContextDocument::RequireSymbol(Part);
	}
	const auto ModTools = Project.parent_path() / "Intermediate/ModTools";
	const auto Variant = Path::PathFromUtf8(Target) / Path::PathFromUtf8(Platform) / Path::PathFromUtf8(Configuration);
	const auto HostTargets = ModTools / "ModHeaderTool/HostTargets" / Variant;
	if (!fs::is_directory(Path::FileSystemPath(HostTargets)))
	{
		return;
	}
	const BuildLock Lock(HostTargets / "Sources");
	for (const auto& Architecture : fs::directory_iterator(Path::FileSystemPath(HostTargets)))
	{
		const auto Name = Architecture.path().filename();
		const auto TargetFile = Architecture.path() / "Target.json";
		if (!fs::is_regular_file(TargetFile))
		{
			continue;
		}
		const auto Descriptor = ContextDocument::ReadJson(TargetFile);
		if (!Descriptor.at("target").value("stockSourceCopies", false))
		{
			continue;
		}
		const auto Sources = ModTools / "Sources" / Variant / Name;
		const auto Generated = ModTools / "ModHeaderTool/Generated" / Variant / Name;
		std::map<fs::path, Json> Rewrites;
		const auto HookMap = Generated / "Diagnostics/HookSources.json";
		if (fs::is_regular_file(Path::FileSystemPath(HookMap)))
		{
			const auto Plan = ContextDocument::ReadJson(HookMap);
			ContextDocument::RequireFormat(Plan, "UMF.HookSourceMap");
			for (const auto& Unit : Plan.at("units"))
			{
				Rewrites.emplace(Path::PathFromUtf8(ContextDocument::Text(Unit, "source")), Unit);
			}
		}
		if (fs::is_directory(Path::FileSystemPath(Sources)))
		{
			for (const auto& Module : fs::directory_iterator(Path::FileSystemPath(Sources)))
			{
				const auto Registration = Module.path() / "Sources.json";
				if (!fs::is_regular_file(Registration))
				{
					continue;
				}
				const auto Layout = ContextDocument::ReadJson(Registration);
				const auto Rules = Path::PathFromUtf8(ContextDocument::Text(Layout, "rules"));
				if (!fs::is_regular_file(Path::FileSystemPath(Rules)) ||
				    Hash::HashFile(Rules) != ContextDocument::Text(Layout, "rulesHash"))
				{
					continue;
				}
				for (const auto& Root : Layout.at("roots"))
				{
					const auto SourcePath = Path::PathFromUtf8(ContextDocument::Text(Root, "source"));
					if (!fs::is_directory(Path::FileSystemPath(SourcePath)))
					{
						continue;
					}
					const auto Source = fs::canonical(Path::FileSystemPath(SourcePath));
					const auto Copy = Path::PathFromUtf8(ContextDocument::Text(Root, "copy"));
					const auto Relative = Path::FileSystemPath(Copy).lexically_relative(Module.path());
					const auto Destination = Path::ResolveGeneratedPath(Module.path(), Path::PathToUtf8(Relative));
					CopySources(Source, Destination, Generated, Rewrites);
				}
			}
		}
	}
}
} // namespace Mod::BuildTool
