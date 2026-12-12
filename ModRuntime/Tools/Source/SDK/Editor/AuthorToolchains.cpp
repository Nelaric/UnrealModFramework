// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.cpp
 * @brief Stages one host compiler and the wasm32 libraries used by the author SDK.
 */
#include "AuthorToolchains.h"

#include "Host/Files/Executable.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Packaging/Workspace.h"
#include "SDK/Process/ToolProcess.h"
#include "Toolchain/AuthorToolchains.h"

#include <array>
#include <set>
#include <stdexcept>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
namespace
{
using Mod::BuildTool::Executable;
using Mod::BuildTool::Path;

void RequireFile(const fs::path& File)
{
	const auto Native = Path::FileSystemPath(File);
	if (!fs::is_regular_file(Native) || !fs::file_size(Native))
	{
		throw std::runtime_error("Missing wasm32 toolchain component: " + Path::PathToUtf8(File));
	}
}

// SDK archives alias compiler executables and headers. Materialize only links
// inside this installation so the published plugin can move independently.
void CopyResource(const fs::path& Root, const fs::path& Source, const fs::path& Destination,
                  std::set<fs::path>& Ancestors)
{
	const auto Resolved = fs::canonical(Source);
	if (!Path::IsInside(Resolved, Root))
	{
		throw std::runtime_error("WASI SDK link outside its installation: " + Path::PathToUtf8(Source));
	}
	if (fs::is_regular_file(Resolved))
	{
		StageFiles::CopyFile(Resolved, Destination);
		return;
	}
	if (!fs::is_directory(Resolved) || !Ancestors.insert(Resolved).second)
	{
		throw std::runtime_error("Unsupported or cyclic WASI SDK resource: " + Path::PathToUtf8(Source));
	}
	for (const auto& Child : fs::directory_iterator(Resolved))
	{
		CopyResource(Root, Child.path(), Destination / Child.path().filename(), Ancestors);
	}
	Ancestors.erase(Resolved);
}

fs::path CompilerResources(const fs::path& Root)
{
	const auto Clang = Root / "lib/clang";
	fs::path Resources;
	if (fs::is_directory(Clang))
	{
		for (const auto& Entry : fs::directory_iterator(Clang))
		{
			if (!fs::is_regular_file(Entry.path() / "lib/wasm32-unknown-wasip1/libclang_rt.builtins.a"))
			{
				continue;
			}
			if (!Resources.empty())
			{
				throw std::runtime_error("Multiple Clang resource versions in WASI SDK: " + Path::PathToUtf8(Clang));
			}
			Resources = Entry.path();
		}
	}
	if (Resources.empty())
	{
		throw std::runtime_error("Missing wasm32-unknown-wasip1/libclang_rt.builtins.a under " +
		                         Path::PathToUtf8(Clang));
	}
	return Resources;
}

// Keep the archive's include search order while removing the long
// multi-target prefixes from distributable libc++ header paths.
struct WasiPaths
{
	fs::path Sysroot;
	fs::path Include;
	fs::path Target;
	std::array<fs::path, 3> Cxx;
	fs::path Libraries;

	WasiPaths(const fs::path& Root, std::string_view Layout)
	{
		const bool Compact = Layout == AuthorToolchainLayout;
		Sysroot = Root / (Compact ? "sys" : "share/wasi-sysroot");
		Include = Sysroot / "include";
		Target = Include / "wasm32-wasip1";
		if (Compact)
		{
			Cxx = {Sysroot / "cxx", Sysroot / "target-cxx", Sysroot / "common-cxx"};
			Libraries = Sysroot / "lib";
		}
		else
		{
			Cxx = {Target / "noeh/c++/v1", Target / "c++/v1", Include / "c++/v1"};
			Libraries = Sysroot / "lib/wasm32-wasip1";
		}
	}
};

void StageSysroot(const fs::path& Root, const WasiPaths& Output)
{
	const WasiPaths Source(Root, OriginalToolchainLayout);
	std::set<fs::path> Ancestors;
	RequireFile(Source.Target / "stdlib.h");
	for (const auto& Entry : fs::directory_iterator(Source.Include))
	{
		const auto Name = Entry.path().filename();
		if (!Path::PathToUtf8(Name).starts_with("wasm32-") && Name != "c++")
		{
			CopyResource(Root, Entry.path(), Output.Include / Name, Ancestors);
		}
	}
	for (const auto& Entry : fs::directory_iterator(Source.Target))
	{
		const auto Name = Entry.path().filename();
		// The only guest ABI is single-threaded wasm32 without exceptions.
		// Stage libc++ separately so C translation units see only C headers.
		if (Name != "eh" && Name != "noeh" && Name != "c++")
		{
			CopyResource(Root, Entry.path(), Output.Target / Name, Ancestors);
		}
	}
	for (std::size_t Index = 0; Index < Source.Cxx.size(); ++Index)
	{
		if (fs::is_directory(Source.Cxx[Index]))
		{
			CopyResource(Root, Source.Cxx[Index], Output.Cxx[Index], Ancestors);
		}
	}
	// Some archives split the configuration and shared libc++ headers.
	for (const auto* Header :
	     {"__config_site", "__verbose_abort", "span", "string", "memory", "map", "functional", "typeinfo"})
	{
		bool Found = false;
		for (const auto& Directory : Output.Cxx)
		{
			const auto Candidate = Path::FileSystemPath(Directory / Header);
			if (fs::is_regular_file(Candidate))
			{
				RequireFile(Candidate);
				Found = true;
				break;
			}
		}
		if (!Found)
		{
			throw std::runtime_error(std::string("Missing wasm32 libc++ header: ") + Header);
		}
	}
	for (const auto* Library : {"libc.a", "noeh/libc++.a", "noeh/libc++abi.a"})
	{
		RequireFile(Source.Libraries / Library);
		CopyResource(Root, Source.Libraries / Library, Output.Libraries / Library, Ancestors);
	}
}

// libc++ and libc++abi normally format fatal messages on stderr, which pulls
// WASI file descriptors into even a vector-only module. Preserve noreturn
// semantics with a guest trap. Do not supply stubs for any system calls.
void BuildAbortRuntime(const fs::path& Output, const WasiPaths& Paths)
{
	const Workspace Work(fs::temp_directory_path());
	Mod::BuildTool::File::WriteFileAtomically(Work.Root / "ModWasmAbort.cpp",
	                                          R"(// Copyright (c) 2026 Nelaric Contributors
#include <__verbose_abort>

_LIBCPP_BEGIN_NAMESPACE_STD
void __libcpp_verbose_abort(const char*, ...) noexcept
{
	__builtin_trap();
}
_LIBCPP_END_NAMESPACE_STD

extern "C" [[noreturn]] void __abort_message(const char*, ...)
{
	__builtin_trap();
}
)");
	const auto Compiler = Output / "bin" / Executable::FileName("clang++");
	const auto Object = Output / "lib/ModWasmAbort.o";
	const auto Resources = Output / "lib/clang";
	const std::vector<std::string> Arguments{"--no-default-config",
	                                         "--target=wasm32-wasip1",
	                                         "-std=c++20",
	                                         "-fno-exceptions",
	                                         "-fvisibility=hidden",
	                                         "-O2",
	                                         "-resource-dir",
	                                         Path::PathToUtf8(Resources),
	                                         "--sysroot=" + Path::PathToUtf8(Paths.Sysroot),
	                                         "-nostdinc",
	                                         "-isystem",
	                                         Path::PathToUtf8(Paths.Cxx[0]),
	                                         "-isystem",
	                                         Path::PathToUtf8(Paths.Cxx[1]),
	                                         "-isystem",
	                                         Path::PathToUtf8(Paths.Cxx[2]),
	                                         "-isystem",
	                                         Path::PathToUtf8(Resources / "include"),
	                                         "-isystem",
	                                         Path::PathToUtf8(Paths.Target),
	                                         "-isystem",
	                                         Path::PathToUtf8(Paths.Include),
	                                         "-c",
	                                         Path::PathToUtf8(fs::absolute(Work.Root / "ModWasmAbort.cpp")),
	                                         "-o",
	                                         Path::PathToUtf8(Object)};
	if (ToolProcess::RunTool(Compiler, Arguments, Work.Root, 120) != 0)
	{
		throw std::runtime_error("Cannot compile the wasm32 libc++ abort runtime with " + Path::PathToUtf8(Compiler));
	}
	RequireFile(Object);
}

void StageWasmCompiler(const fs::path& Root, const fs::path& Output, std::string_view Layout)
{
	std::set<fs::path> Ancestors;
	const auto Copy = [&](const fs::path& Source, const fs::path& Relative)
	{ CopyResource(Root, Source, Output / Relative, Ancestors); };
	const auto Required = [&](const fs::path& Relative)
	{
		RequireFile(Root / Relative);
		Copy(Root / Relative, Relative);
	};
	for (const auto* Program : {"clang++", "wasm-ld"})
	{
		const auto Relative = fs::path("bin") / Executable::FileName(Program);
		Required(Relative);
#ifndef _WIN32
		// Preserve executable tools even with a restrictive publishing umask.
		fs::permissions(Output / Relative, fs::perms::owner_exec, fs::perm_options::add);
#endif
	}
	for (const auto* Directory : {"bin", "lib"})
	{
		for (const auto& Entry : fs::directory_iterator(Root / Directory))
		{
			const auto Name = Entry.path().filename();
			if (Name.extension() == ".dll" || Name.extension() == ".dylib" || Name.extension() == ".so" ||
			    Path::PathToUtf8(Name).find(".so.") != std::string::npos)
			{
				Copy(Entry.path(), fs::path(Directory) / Name);
			}
		}
	}
	const auto Resources = CompilerResources(Root);
	RequireFile(Resources / "include/stddef.h");
	Copy(Resources / "include", "lib/clang/include");
	const auto Builtins = Resources / "lib/wasm32-unknown-wasip1/libclang_rt.builtins.a";
	RequireFile(Builtins);
	Copy(Builtins, "lib/clang/libclang_rt.builtins.a");

	const WasiPaths Paths(Output, Layout);
	StageSysroot(Root, Paths);
	BuildAbortRuntime(Output, Paths);
	for (const auto* Relative : {"VERSION", "LICENSE", "LICENSE.txt", "LICENSE.md", "share/doc", "share/licenses"})
	{
		if (fs::exists(Root / Relative))
		{
			Copy(Root / Relative, Relative);
		}
	}
}
} // namespace

void StageAuthorToolchains(const fs::path& ProjectDirectory, const fs::path& Plugin, std::string_view Layout)
{
	if (Layout != AuthorToolchainLayout && Layout != OriginalToolchainLayout)
	{
		throw std::runtime_error("Unsupported author SDK toolchain layout.");
	}
	const Workspace Work(fs::temp_directory_path());
#ifndef _WIN32
	fs::permissions(Work.Root, fs::perms::owner_all, fs::perm_options::replace);
#endif
	const auto Toolchains =
	    Platform::DiscoverAuthorToolchains({ProjectDirectory, Work.Root}, [](std::string_view Message)
	                                       { BuildProgress::ReportStage("PrepareWasmTools", std::string(Message)); });
	if (Toolchains.size() != 1 || Toolchains.front().Name != "Wasm")
	{
		throw std::runtime_error("The author SDK requires a single wasm32 toolchain.");
	}
	StageWasmCompiler(Toolchains.front().Root, fs::absolute(Plugin / "Resources/Toolchains/Wasm"), Layout);
}
} // namespace Mod::SDKTool
