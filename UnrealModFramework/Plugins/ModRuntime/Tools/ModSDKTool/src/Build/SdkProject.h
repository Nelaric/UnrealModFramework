// Copyright (c) 2026 Nelaric Contributors
/** @file SdkProject.h */
#pragma once

#include <filesystem>

namespace Mod::SdkTool
{
struct SdkRequest;

class SdkProject
{
public:
	/// Loads project settings and resolves SDK inputs from existing UBT generations.
	static void Resolve(const std::filesystem::path& Directory, SdkRequest& Request);
};
} // namespace Mod::SdkTool
