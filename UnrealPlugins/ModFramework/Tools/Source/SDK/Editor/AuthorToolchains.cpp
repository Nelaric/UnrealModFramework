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
#include "Unreal/UnrealHost.h"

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
	if (!fs::is_regular_file(File) || !fs::file_size(File))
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

// libc++ and libc++abi normally format fatal messages on stderr, which pulls
// WASI file descriptors into even a vector-only module. Preserve noreturn
// semantics with a guest trap. Do not supply stubs for any system calls.
void BuildAbortRuntime(const fs::path& Output)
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
	const auto Include = Output / "share/wasi-sysroot/include";
	const auto Target = Include / "wasm32-wasip1";
	const std::vector<std::string> Arguments{"--no-default-config",
	                                         "--target=wasm32-wasip1",
	                                         "-std=c++20",
	                                         "-fno-exceptions",
	                                         "-fvisibility=hidden",
	                                         "-O2",
	                                         "-nostdinc",
	                                         "-isystem",
	                                         Path::PathToUtf8(Target / "noeh/c++/v1"),
	                                         "-isystem",
	                                         Path::PathToUtf8(Target / "c++/v1"),
	                                         "-isystem",
	                                         Path::PathToUtf8(Include / "c++/v1"),
	                                         "-isystem",
	                                         Path::PathToUtf8(Output / "lib/clang/include"),
	                                         "-isystem",
	                                         Path::PathToUtf8(Target),
	                                         "-isystem",
	                                         Path::PathToUtf8(Include),
	                                         "-c",
	                                         "ModWasmAbort.cpp",
	                                         "-o",
	                                         Path::PathToUtf8(Object)};
	if (ToolProcess::RunTool(Compiler, Arguments, Work.Root, 120) != 0)
	{
		throw std::runtime_error("Cannot compile the wasm32 libc++ abort runtime with " + Path::PathToUtf8(Compiler));
	}
	RequireFile(Object);
}

void StageWasmCompiler(const fs::path& Root, const fs::path& Output)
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
		Required(fs::path("bin") / Executable::FileName(Program));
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

	const fs::path Sysroot = "share/wasi-sysroot";
	const auto Include = Sysroot / "include";
	const auto Target = Include / "wasm32-wasip1";
	const auto Libraries = Sysroot / "lib/wasm32-wasip1";
	RequireFile(Root / Target / "stdlib.h");
	for (const auto& Entry : fs::directory_iterator(Root / Include))
	{
		const auto Name = Entry.path().filename();
		if (!Path::PathToUtf8(Name).starts_with("wasm32-") || Name == "wasm32-wasip1")
		{
			Copy(Entry.path(), Include / Name);
		}
	}
	// libc++ may split its configuration, target headers and shared headers.
	for (const auto* Header : {"__config_site", "span", "string", "memory", "map", "functional", "typeinfo"})
	{
		if (!fs::is_regular_file(Output / Target / "noeh/c++/v1" / Header) &&
		    !fs::is_regular_file(Output / Target / "c++/v1" / Header) &&
		    !fs::is_regular_file(Output / Include / "c++/v1" / Header))
		{
			throw std::runtime_error(std::string("Missing wasm32 libc++ header: ") + Header);
		}
	}
	Required(Libraries / "libc.a");
	for (const auto* Library : {"libc++.a", "libc++abi.a"})
	{
		Required(Libraries / "noeh" / Library);
	}
	BuildAbortRuntime(Output);
	for (const auto* Relative : {"VERSION", "LICENSE", "LICENSE.txt", "LICENSE.md", "share/doc", "share/licenses"})
	{
		if (fs::exists(Root / Relative))
		{
			Copy(Root / Relative, Relative);
		}
	}
}
} // namespace

void StageAuthorToolchains(const Json& Providers, const fs::path& ProjectDirectory, const fs::path& Plugin)
{
	// Other adapters bring their tools in their resource directory. Only the built-in C++ compiler
	// needs a separate host-specific toolchain installation.
	if (!Providers.contains("Wasm"))
	{
		return;
	}
	const auto Toolchains =
	    Platform::DiscoverAuthorToolchains({ProjectDirectory}, [](std::string_view Message)
	                                       { BuildProgress::ReportStage("PrepareAuthorTools", std::string(Message)); });
	if (Toolchains.size() != 1 || Toolchains.front().Name != "Wasm")
	{
		throw std::runtime_error("The author SDK requires a single wasm32 toolchain.");
	}
	StageWasmCompiler(Toolchains.front().Root, Plugin / "Resources/Toolchains/Wasm");
}

void InstallAuthorToolchains(const Json& Manifest, const fs::path& ProjectDirectory, const fs::path& Bundle,
                             const fs::path& Author)
{
	if (Manifest.at("authoring").contains("Wasm"))
	{
		const auto& Editor = Manifest.at("editor");
		if (Editor.at("platform") != Tools::UnrealHost::Platform ||
		    Editor.at("architecture") != Tools::UnrealHost::Architecture)
		{
			throw std::runtime_error("Publish the WASM author toolchain on the matching SDK Editor host.");
		}
		StageFiles::CopyTree(Bundle / "Native", Author / "Native");
		StageAuthorToolchains(Manifest.at("authoring"), ProjectDirectory, Author);
	}
}
} // namespace Mod::SDKTool
