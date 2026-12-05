// Copyright (c) 2026 Nelaric Contributors
/** @file Workspace.h */
#pragma once

#include <filesystem>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;

struct Workspace
{
	enum class Layout
	{
		Temporary,
		Fixed
	};

	fs::path Root;
	explicit Workspace(const fs::path& Base);
	Workspace(const fs::path& Base, Layout Layout);
	~Workspace();

private:
	Layout Kind;
};
} // namespace Mod::SdkTool
