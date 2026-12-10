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
		/// Owns a unique staging directory below Base.
		Temporary,
		/// Reuses an empty or marked work directory and clears it at teardown.
		Fixed,
		/// Owns a fresh output directory until KeepOutput commits it.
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
