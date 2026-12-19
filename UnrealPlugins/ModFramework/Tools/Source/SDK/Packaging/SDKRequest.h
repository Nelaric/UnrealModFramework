// Copyright (c) 2026 Nelaric Contributors
/** @file SDKRequest.h
 * @brief Carries the selected target and paths for an SDK build.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/**
 * @note
 * If you want to change the module name that Mod developers reference
 * when creating Mods for your game,
 * please make this change based on
 * the source version of this plugin and recompile it.
 */
inline constexpr char RuntimeModuleName[] = "GameExport";

/// Selects the versioned, current or author release publication layout.
enum class SDKPublication
{
	/// Publishes to a version-specific SDK directory.
	Versioned,
	/// Refreshes the current SDK directory.
	Current,
	/// Produces the files for an author SDK release.
	AuthorRelease
};

/// Validated SDK inputs; source semantics belong to their export producers.
struct SDKRequest
{
	/// Project SDK settings file.
	fs::path File;
	/// SDK settings and resolved inputs used to describe the plan.
	Json Document;
	/// Frozen public contract and projection supplied by the generator.
	Json Contract;
	/// Canonical public contract file.
	fs::path ContractFile;
	/// Game project that owns the SDK settings and generated inputs.
	fs::path Project;
	/// Bundle directory owned by MDT.
	fs::path Output;
	/// Filesystem location for cancellation used by the SDK request.
	fs::path CancellationFile;
	/// Records the publication selected for the SDK request.
	SDKPublication Publication = SDKPublication::Versioned;
	/// Flag consulted when handling contract only in the SDK request.
	bool bContractOnly = false;
	/// Flag consulted when handling development in the SDK request.
	bool bDevelopment = false;
	/// .NET host selected by the UE toolchain.
	fs::path Dotnet;
	/// Actual UE AutomationTool assembly.
	fs::path AutomationTool;
	/// Author-only module registrations for this exact target set.
	Json Authoring = Json::object();
	/// Input snapshots for the registered adapter headers and resources.
	Json AuthorFiles = Json::array();
	/// Producer targets and immutable generation identities.
	Json Targets = Json::array();
	/// Standalone Client source compiled in the shared UE module only.
	Json ClientSource;
	/// Public include paths mapped to validated generated source files.
	Json Headers = Json::array();
	/// Optional hash-checked public connection descriptor supplied by MHT.
	Json ConnectionArtifact = nullptr;
	/// Optional declaration export used to generate the global Mod entry points.
	Json LifecycleArtifact = nullptr;
	/// Editor's exact resource bytes and the shared host content identity.
	Json HostContentArtifact = nullptr;
	/// Fingerprint of the frozen SDK input set.
	std::string Fingerprint;
	/// Input files protected from result writes and mid-build changes.
	Json Inputs = Json::array();

	/** @brief Whether the validated producer supplies both the C++ projection
	 * and a guest contract. Reflected UE headers alone do not enable WASM.
	 * @return True when the SDK writer can emit the guest include tree.
	 */
	bool HasWasmAuthoring() const
	{
		return Authoring.contains("Wasm") && Contract.contains("wasm") &&
		       Contract.value("nativeAuthoringVersion", -1) == 1;
	}
};
} // namespace Mod::SDKTool
