// Copyright (c) 2026 Nelaric Contributors
/** @file Extension.h */
#pragma once

#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::HeaderTool
{
struct GenerationModel;

/// Binds an extension phase to its resolved host method.
struct ExtensionHostMember
{
	std::string Endpoint;
	std::string ParameterType;
	std::string ReturnType;
	bool bNoexcept = false;
	std::string CommitPayload;

	bool operator==(const ExtensionHostMember&) const = default;
};

/// Models a Hook or Event, including dispatch stages and payload ABI.
struct Extension
{
	bool bHook = false;
	bool bQueued = false;
	bool bImmediateUnsubscribe = false;
	bool bPre = false;
	bool bPost = false;
	bool bOn = false;
	bool bAuthorityOnly = true;
	std::uint8_t Operations = 0;
	std::string Id;
	std::string DispatchId;
	std::string Module;
	std::string Name;
	std::string Owner;
	std::string ReflectedOwnerPath;
	std::string Version;
	std::string Scalar = "float";
	std::string PayloadCpp;
	std::string PayloadKind;
	std::string PayloadLayout;
	std::string PayloadPath;
	std::string PayloadTypeId;
	std::string PayloadViewSignature;
	std::string PayloadHeader;
	std::string Permission;
	std::string PublishPermission;
	std::string BlueprintClass;
	std::string Input;
	std::string Output;
	std::string OutputRole;
	std::string SourceSignature;
	std::string DefinitionUsr;
	std::string HookReturn;
	std::vector<std::string> HookArguments;
	std::string Header;
	std::string Location;
	ExportMacro Macro;
	ExtensionHostMember HostMember;

	std::string BlueprintPayloadType() const;
	bool UsesNativeCall() const;
	std::string CppHelperName() const;
	std::string SourceDispatcherName() const
	{
		return CppHelperName() + "_Source";
	}
	nlohmann::json Describe() const;
	std::string Signature() const;
};

bool IsExtensionScalar(std::string_view Type);
/// Registers an extension or reconciles another declaration of it.
void AddExtension(GenerationModel& Model, Extension Entry);
} // namespace Mod::HeaderTool
