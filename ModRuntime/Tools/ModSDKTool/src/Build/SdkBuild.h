// Copyright (c) 2026 Nelaric Contributors
/** @file SdkBuild.h */
#pragma once

#include "ModSDKTool/src/Build/SdkRequest.h"

#include <filesystem>
#include <functional>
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
	/// Resolves the requested Editor and Game contract generations.
	SdkBuild(const fs::path& Directory, fs::path PublicationRoot, Json Profiles, SdkPublication Publication);

	/// Resolves native plans and public headers without compiling libraries.
	Json Plan();
	/// Builds native libraries and plugins and publishes the SDK bundle.
	Json Build(const std::function<Json(const fs::path&, const Json&)>& VerifyGame = {},
	           const std::function<void()>& ValidateBeforePublish = {});

private:
	SdkRequest ReadRequest(const fs::path& Directory, SdkPublication Publication) const;
	void ValidatePublishInputs() const;

	fs::path PublicationRoot;
	Json Profiles;
	SdkRequest Request;
};
} // namespace Mod::SdkTool
