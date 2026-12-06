// Copyright (c) 2026 Nelaric Contributors
/** @file Workspace.h */
#pragma once

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

struct Workspace
{
	enum class Layout
	{
		Temporary,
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
