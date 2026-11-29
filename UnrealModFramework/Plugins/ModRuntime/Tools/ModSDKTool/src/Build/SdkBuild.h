// Copyright (c) 2026 Nelaric Contributors
/** @file SdkBuild.h */
#pragma once

#include "ModSDKTool/src/Build/SdkRequest.h"

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Owns one validated SDK build request and its resolved plan.
class SdkBuild
{
public:
	/// Resolves SDK settings and build products in the given game directory.
	explicit SdkBuild(const fs::path& Directory);

	/// Resolves native plans and public headers without compiling libraries.
	Json Plan();
	/// Builds native libraries and plugins and publishes the SDK bundle.
	Json Build();

private:
	static SdkRequest ReadRequest(const fs::path& Directory);
	void ValidatePublishInputs() const;

	SdkRequest Request;
};
} // namespace Mod::SdkTool
