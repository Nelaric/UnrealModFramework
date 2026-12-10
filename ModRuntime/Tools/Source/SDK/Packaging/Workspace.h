// Copyright (c) 2026 Nelaric Contributors
/** @file Workspace.h
 * @brief Manages the workspace used to assemble an author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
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

	/// Filesystem location for root used by the workspace.
	fs::path Root;
	/** @brief Initializes a workspace for author SDK generation.
	 * @param Base Base used to resolve paths or positions for this operation.
	 */
	explicit Workspace(const fs::path& Base);
	/** @brief Initializes a workspace for author SDK generation.
	 * @param Base Base used to resolve paths or positions for this operation.
	 * @param Layout Layout supplied for the current operation.
	 */
	Workspace(const fs::path& Base, Layout Layout);
	/// Releases temporary assembly resources owned by this workspace.
	~Workspace();

	/// Retains the completed output on disk.
	void KeepOutput() noexcept
	{
		bKeepOutput = true;
	}

private:
	/// Records the kind selected for the workspace.
	Layout Kind;
	/// Flag consulted when handling keep output in the workspace.
	bool bKeepOutput = false;
};
} // namespace Mod::SDKTool
