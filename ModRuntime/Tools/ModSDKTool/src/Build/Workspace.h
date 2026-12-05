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
		/// Removes the fixed directory and its ownership marker when the operation ends.
		FixedTemporary
	};

	fs::path Root;
	explicit Workspace(const fs::path& Base);
	Workspace(const fs::path& Base, Layout Layout);
	~Workspace();

private:
	Layout Kind;
};
} // namespace Mod::SDKTool
