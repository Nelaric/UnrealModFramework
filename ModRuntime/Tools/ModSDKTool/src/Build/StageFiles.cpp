// Copyright (c) 2026 Nelaric Contributors
#include "StageFiles.h"

#include "Common/Files/Path.h"

#include <filesystem>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#include "ModSDKTool/src/Process/Handle.h"

#include <ktmw32.h>
#undef CopyFile
#else
#include <cerrno>
#include <stdio.h>
#ifdef __linux__
#include <fcntl.h>
#endif
#endif

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

void StageFiles::CopyFile(const fs::path& Source, const fs::path& Destination)
{
	fs::create_directories(Path::FileSystemPath(Destination.parent_path()));
	fs::copy_file(Path::FileSystemPath(Source), Path::FileSystemPath(Destination));
}

void StageFiles::CopyTree(const fs::path& Source, const fs::path& Destination)
{
	const auto NativeSource = Path::FileSystemPath(Source);
	if (!fs::is_directory(NativeSource))
	{
		throw std::runtime_error("Missing package directory: " + Mod::BuildTool::Path::PathToUtf8(Source));
	}
	for (const fs::directory_entry& Entry : fs::recursive_directory_iterator(NativeSource))
	{
		if (Entry.is_symlink())
		{
			throw std::runtime_error("SDK packages cannot contain symbolic links.");
		}
		if (Entry.is_regular_file())
		{
			CopyFile(Entry.path(), Destination / Entry.path().lexically_relative(NativeSource));
		}
	}
}
void StageFiles::ReplaceDirectory(const fs::path& Incoming, const fs::path& Destination)
{
#ifdef _WIN32
	const fs::path Previous = Path::FileSystemPath(Incoming.parent_path() / "Previous");
	const fs::path NativeIncoming = Path::FileSystemPath(Incoming);
	const fs::path NativeDestination = Path::FileSystemPath(Destination);
	// Closing an uncommitted transaction rolls back both moves.
	const Handle Transaction{CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr)};
	if (Transaction.Value == INVALID_HANDLE_VALUE ||
	    !MoveFileTransactedW(NativeDestination.c_str(), Previous.c_str(), nullptr, nullptr, 0, Transaction.Value) ||
	    !MoveFileTransactedW(NativeIncoming.c_str(), NativeDestination.c_str(), nullptr, nullptr, 0,
	                         Transaction.Value) ||
	    !CommitTransaction(Transaction.Value))
	{
		const std::error_code Error(static_cast<int>(GetLastError()), std::system_category());
		throw fs::filesystem_error("Cannot atomically replace the SDK directory (requires local NTFS)", Destination,
		                           Error);
	}
#else
#ifdef __APPLE__
	const int Result = renamex_np(Incoming.c_str(), Destination.c_str(), RENAME_SWAP);
#else
	const int Result = renameat2(AT_FDCWD, Incoming.c_str(), AT_FDCWD, Destination.c_str(), RENAME_EXCHANGE);
#endif
	if (Result != 0)
	{
		const std::error_code Error(errno, std::generic_category());
		throw fs::filesystem_error("Cannot atomically replace the SDK directory", Destination, Error);
	}
#endif
}
} // namespace Mod::SdkTool
