// Copyright (c) 2026 Nelaric Contributors
/** @file Workspace.h */
#pragma once

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Owns temporary or output paths for the duration of one SDK build.
struct Workspace
{
	/// Selects the creation and cleanup policy for the workspace.
	enum class Layout
	{
		/// Owns a unique child of the base directory until cleanup.
		Temporary,
		/// Reuses an owned work directory and clears its contents on exit.
		Fixed,
		/// Owns a newly created output until the build completes.
		Output
	};

	fs::path Root;
	explicit Workspace(const fs::path& Base);
	Workspace(const fs::path& Base, Layout Layout);
	~Workspace();

	/// Retains the completed output on disk.
	void KeepOutput() noexcept
	{
		bKeepOutput = true;
	}

private:
	Layout Kind;
	bool bKeepOutput = false;
};
} // namespace Mod::SDKTool
