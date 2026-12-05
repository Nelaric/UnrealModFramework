// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBuild.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Owns one validated SDK build request and its resolved plan.
class SDKBuild
{
public:
	/// Resolves SDK settings and build products in the given game directory.
	explicit SDKBuild(const fs::path& Directory);
	/// Resolves the requested Editor and Game contract generations.
	SDKBuild(const fs::path& Directory, fs::path PublicationRoot, Json Profiles, SDKPublication Publication);

	/// Resolves native plans and public headers without compiling libraries.
	Json Plan();
	/// Builds native libraries and plugins and publishes the SDK bundle.
	Json Build(const std::function<Json(const fs::path&, const Json&)>& VerifyGame = {},
	           const std::function<void()>& ValidateBeforePublish = {});

private:
	SDKRequest ReadRequest(const fs::path& Directory, SDKPublication Publication) const;
	void ValidatePublishInputs() const;

	fs::path PublicationRoot;
	Json Profiles;
	SDKRequest Request;
};
} // namespace Mod::SDKTool
