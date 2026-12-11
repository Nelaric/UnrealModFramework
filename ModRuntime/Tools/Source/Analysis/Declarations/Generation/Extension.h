// Copyright (c) 2026 Nelaric Contributors
/** @file Extension.h
 * @brief Represents Hook and Event exports in the generation model.
 * @details Part of ModTool's declaration analysis.
 */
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
	/// Records the endpoint selected for the extension host member.
	std::string Endpoint;
	/// Records the parameter type selected for the extension host member.
	std::string ParameterType;
	/// Records the return type selected for the extension host member.
	std::string ReturnType;
	/// Flag consulted when handling noexcept in the extension host member.
	bool bNoexcept = false;
	/// Records the commit payload selected for the extension host member.
	std::string CommitPayload;

	/** @brief Compares the associated extension host member values.
	 * @return Whether the extension host member accepted the requested operation.
	 */
	bool operator==(const ExtensionHostMember&) const = default;
};

/// Models a Hook or Event, including dispatch stages and payload ABI.
struct Extension
{
	/// Flag consulted when handling hook in the extension.
	bool bHook = false;
	/// Flag consulted when handling queued in the extension.
	bool bQueued = false;
	/// Flag consulted when handling immediate unsubscribe in the extension.
	bool bImmediateUnsubscribe = false;
	/// Flag consulted when handling pre in the extension.
	bool bPre = false;
	/// Flag consulted when handling post in the extension.
	bool bPost = false;
	/// Flag consulted when handling on in the extension.
	bool bOn = false;
	/// Flag consulted when handling authority only in the extension.
	bool bAuthorityOnly = true;
	/// Records the operations selected for the extension.
	std::uint8_t Operations = 0;
	/// Lookup identity of this entry in declaration generation.
	std::string Id;
	/// Identifier used by the extension to match the dispatch.
	std::string DispatchId;
	/// Module whose inputs or declarations are being processed.
	std::string Module;
	/// Name by which this record is identified in declaration generation.
	std::string Name;
	/// Owner whose lifetime or scope governs the operation.
	std::string Owner;
	/// Filesystem location for reflected owner used by the extension.
	std::string ReflectedOwnerPath;
	/// Version used to select the supported contract.
	std::string Version;
	/// Records the scalar selected for the extension.
	std::string Scalar = "float";
	/// Records the payload C++ selected for the extension.
	std::string PayloadCpp;
	/// Records the payload kind selected for the extension.
	std::string PayloadKind;
	/// Records the payload layout selected for the extension.
	std::string PayloadLayout;
	/// Filesystem location for payload used by the extension.
	std::string PayloadPath;
	/// Identifier used by the extension to match the payload type.
	std::string PayloadTypeId;
	/// Records the payload view signature selected for the extension.
	std::string PayloadViewSignature;
	/// Records the payload header selected for the extension.
	std::string PayloadHeader;
	/// Records the permission selected for the extension.
	std::string Permission;
	/// Records the publish permission selected for the extension.
	std::string PublishPermission;
	/// Records the blueprint class selected for the extension.
	std::string BlueprintClass;
	/// Stores the text used by the extension.
	std::string Input;
	/// Stores the text used by the extension.
	std::string Output;
	/// Records the output role selected for the extension.
	std::string OutputRole;
	/// Records the source signature selected for the extension.
	std::string SourceSignature;
	/// Records the definition usr selected for the extension.
	std::string DefinitionUsr;
	/// Records the hook return selected for the extension.
	std::string HookReturn;
	/// Collection of hook arguments tracked by the extension.
	std::vector<std::string> HookArguments;
	/// Records the header selected for the extension.
	std::string Header;
	/// Records the location selected for the extension.
	std::string Location;
	/// Source export marker that owns this extension declaration.
	ExportMacro Macro;
	/// Records the host member selected for the extension.
	ExtensionHostMember HostMember;

	/** @brief Handles blueprint payload type for the extension.
	 * @return Text result for blueprint payload type.
	 */
	std::string BlueprintPayloadType() const;
	/** @brief Handles uses native call for the extension.
	 * @return Whether the extension accepted the requested operation.
	 */
	bool UsesNativeCall() const;
	/** @brief Returns the C++ helper name associated with the extension.
	 * @return Text result for C++ helper name.
	 */
	std::string CppHelperName() const;
	/** @brief Handles source dispatcher name for the extension.
	 * @return Text result for source dispatcher name.
	 */
	std::string SourceDispatcherName() const
	{
		return CppHelperName() + "_Source";
	}
	/** @brief Describes the extension for declaration generation.
	 * @return JSON result for describe.
	 */
	nlohmann::json Describe() const;
	/** @brief Handles signature for the extension.
	 * @return Text result for signature.
	 */
	std::string Signature() const;
};

/** @brief Reports whether the current value is extension scalar.
 * @param Type Text supplied to the header tool.
 * @return True when the extension scalar condition holds.
 */
bool IsExtensionScalar(std::string_view Type);
/** @brief Registers an extension or reconciles another declaration of it.
 * @param Model Model supplied for the current operation.
 * @param Entry Extension supplied to the header tool.
 */
void AddExtension(GenerationModel& Model, Extension Entry);
} // namespace Mod::HeaderTool
