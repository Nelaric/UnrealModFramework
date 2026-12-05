// Copyright (c) 2026 Nelaric Contributors
#include "Workspace.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/TemporaryName.h"
#include "ModSDKTool/src/Build/PathRelations.h"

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
	if (!PathRelations::SamePath(Real, Parent / Directory.filename()))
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
	if (Kind != Layout::Temporary)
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

	fs::create_directories(Path::FileSystemPath(Base));
	Root = Base / Mod::BuildTool::Path::PathFromUtf8("umf-mst-" + Mod::BuildTool::TemporaryName::UniqueSuffix());
	if (!fs::create_directory(Path::FileSystemPath(Root)))
	{
		throw std::runtime_error("Cannot create an exclusive MST workspace.");
	}
}

Workspace::~Workspace()
{
	const auto Directory = Path::FileSystemPath(Root);
	std::error_code Error;
	if (Kind == Layout::Temporary)
	{
		fs::remove_all(Directory, Error);
		return;
	}
	ClearFixed(Directory, Error);
	if (Kind == Layout::FixedTemporary)
	{
		if (!Error)
		{
			fs::remove(Directory / MarkerName, Error);
		}
		if (!Error)
		{
			fs::remove(Directory, Error);
		}
		if (Error)
		{
			std::cerr << "Cannot remove the SDK publication workspace " << Path::PathToUtf8(Root) << ": "
			          << Error.message() << '\n';
		}
	}
}
} // namespace Mod::SDKTool
