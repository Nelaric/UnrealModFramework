// Copyright (c) 2026 Nelaric Contributors
#include "Workspace.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Host/Files/TemporaryName.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <system_error>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

namespace
{
constexpr const char* MarkerName = ".umf-sdk-workspace";
constexpr const char* MarkerContents = "UMF SDK workspace\n";

void ClearFixed(const fs::path& Directory, std::error_code& Error)
{
	const auto Parent = fs::canonical(Directory.parent_path(), Error);
	if (Error)
	{
		return;
	}
	const auto Real = fs::canonical(Directory, Error);
	if (Error)
	{
		return;
	}
	if (!Mod::BuildTool::Path::SamePath(Real, Parent / Directory.filename()))
	{
		Error = std::make_error_code(std::errc::invalid_argument);
		return;
	}
	for (fs::directory_iterator Entry(Directory, Error), End; !Error && Entry != End; Entry.increment(Error))
	{
		if (Entry->path().filename() != MarkerName)
		{
			fs::remove_all(Entry->path(), Error);
		}
	}
}
} // namespace

Workspace::Workspace(const fs::path& Base) : Workspace(Base, Layout::Temporary)
{
}

Workspace::Workspace(const fs::path& Base, Layout InLayout) : Kind(InLayout)
{
	if (Kind == Layout::Output)
	{
		Root = fs::absolute(Base).lexically_normal();
		const auto Directory = Path::FileSystemPath(Root);
		fs::create_directories(Directory.parent_path());
		if (!fs::create_directory(Directory))
		{
			throw std::runtime_error("The SDK output already exists: " + Path::PathToUtf8(Root));
		}
		return;
	}
	if (Kind == Layout::Fixed)
	{
		Root = fs::absolute(Base).lexically_normal();
		const auto Directory = Path::FileSystemPath(Root);
		const auto Marker = Directory / MarkerName;
		const auto Status = fs::symlink_status(Directory);
		if (fs::exists(Status))
		{
			if (!fs::is_directory(Status) ||
			    (!fs::is_empty(Directory) && (!fs::is_regular_file(fs::symlink_status(Marker)) ||
			                                  Mod::BuildTool::File::ReadFile(Marker) != MarkerContents)))
			{
				throw std::runtime_error("Cannot replace an unrelated SDK workspace: " + Path::PathToUtf8(Root));
			}
			std::error_code Error;
			ClearFixed(Directory, Error);
			if (Error)
			{
				throw fs::filesystem_error("Cannot reset the SDK workspace", Root, Error);
			}
		}
		else
		{
			fs::create_directories(Directory);
		}
		Mod::BuildTool::File::WriteFileAtomically(Marker, MarkerContents);
		return;
	}

	const auto Parent = Path::FileSystemPath(Base);
	fs::create_directories(Parent);
	// Windows TEMP can contain short names. Snapshot destinations are checked against the physical root.
	Root = fs::canonical(Parent) / Path::PathFromUtf8("umf-mst-" + Mod::BuildTool::TemporaryName::UniqueSuffix());
	if (!fs::create_directory(Path::FileSystemPath(Root)))
	{
		throw std::runtime_error("Cannot create an exclusive MST workspace.");
	}
}

Workspace::~Workspace()
{
	const auto Directory = Path::FileSystemPath(Root);
	std::error_code Error;
	if (Kind == Layout::Fixed)
	{
		ClearFixed(Directory, Error);
	}
	else if (Kind == Layout::Temporary)
	{
		fs::remove_all(Directory, Error);
	}
	else if (!bKeepOutput)
	{
		ClearFixed(Directory, Error);
		if (!Error)
		{
			fs::remove(Directory, Error);
		}
		if (Error)
		{
			std::cerr << "Cannot remove the incomplete SDK output " << Path::PathToUtf8(Root) << ": " << Error.message()
			          << '\n';
		}
	}
}
} // namespace Mod::SDKTool
