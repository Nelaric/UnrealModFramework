// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportMetadataSchema.h
 * @brief Shared metadata schema used by the Editor and native tools.
 * @details Part of the ExportMetadata module.
 */
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace Mod::ExportMetadata
{
/// Shares supported metadata names with native declaration tools.
namespace Schema
{
/// Version of the resolved UE metadata option snapshot.
inline constexpr int SnapshotVersion = 0;
/// Generated option snapshot path relative to the project root.
inline constexpr const char* SnapshotPath = "Intermediate/ModTools/ModHeaderTool/MetadataOptions.json";
/// Default declaration export version.
inline constexpr const char* DefaultExportVersion = "1.0.0";
/// Default scope for Blueprint APIs and the supported Event source scope.
inline constexpr const char* WorldScope = "World";
/// Scope of the API of a LocalPlayer subsystem.
inline constexpr const char* PlayerScope = "Player";
/// Supported API thread policy.
inline constexpr const char* DefaultAPIThread = "GameThread";
/// Delivers events during the current game-thread dispatch.
inline constexpr const char* DefaultEventPublishRule = "Immediate";
/// Delivers events on the next tick of their world.
inline constexpr const char* NextTickEventPublishRule = "NextTick";
/// Default authority for extension dispatch.
inline constexpr const char* DefaultAuthority = "Server";
/// Supported Hook stages in the metadata contract.
inline constexpr std::array<std::string_view, 3> HookStages = {"Pre", "On", "Post"};
/// Authority policies for synchronous World extensions.
inline constexpr std::array<std::string_view, 2> ExtensionAuthorities = {"Server", "Any"};
/// Policies for retiring an Event subscription during dispatch.
inline constexpr std::array<std::string_view, 2> EventUnsubscribeRules = {"Deferred", "Immediate"};

/// A Hook operation and the stage that must be open to allow it.
struct FHookOperationSpec
{
	/// Operation name in the declaration.
	const char* Name;
	/// Required stage name in the declaration.
	const char* Stage;
};

/// Hook operations and their required stages in the extension contract.
inline constexpr std::array<FHookOperationSpec, 5> HookOperations = {{
    {"ModifyInputs", "Pre"},
    {"Cancel", "Pre"},
    {"Wrap", "On"},
    {"Replace", "On"},
    {"ModifyResult", "Post"},
}};

/** @brief Matches a supported Hook stage name case-sensitively.
 * @param Name Name supplied for the current operation.
 * @return True when the hook stage condition holds.
 */
inline constexpr bool IsHookStage(std::string_view Name)
{
	for (const std::string_view Stage : HookStages)
	{
		if (Stage == Name)
		{
			return true;
		}
	}
	return false;
}

/** @brief Finds a published Hook operation by its exact name.
 * @param Name Case-sensitive declaration token.
 * @return A pointer into the static operation table, or nullptr.
 */
inline constexpr const FHookOperationSpec* FindHookOperation(std::string_view Name)
{
	for (const FHookOperationSpec& Operation : HookOperations)
	{
		if (Name == Operation.Name)
		{
			return &Operation;
		}
	}
	return nullptr;
}

/// Literal shapes supported by the declaration DSL.
enum class EFieldType
{
	/// An arbitrary string literal.
	Text,
	/// A nonempty string literal.
	NonEmptyText,
	/// A two- or three-component numeric version string.
	Version,
	/// One configured identifier or string.
	Choice,
	/// A parenthesized list of configured identifiers or strings.
	ChoiceList,
	/// A qualified C++ struct name.
	StructType,
	/// A parenthesized list of quoted C++ class names.
	ClassNameList,
	/// A parenthesized list of quoted function names.
	FunctionNameList,
	/// An unqualified C++ member identifier.
	MemberName,
	/// A bare field whose presence enables the option.
	Flag,
};

/// A declaration field and its choice source.
struct FFieldSpec
{
	/// Field name in the declaration.
	const char* Name;
	/// Required literal shape.
	EFieldType Type;
	/// Choice-set key, or null when no choice lookup applies.
	const char* ChoiceKey;
	/// Whether the field must be explicitly supplied.
	bool bRequired;
	/// Default scalar or single list entry. Null means no default.
	const char* Default = nullptr;
};

/// Fields shared by API and Event declarations.
inline constexpr std::array<FFieldSpec, 3> CommonFields = {{
    {"ExportVersion", EFieldType::Version, nullptr, false, DefaultExportVersion},
    {"DisplayName", EFieldType::NonEmptyText, nullptr, false},
    {"Description", EFieldType::Text, nullptr, false},
}};
/// Former names accepted by API and Hook declarations.
inline constexpr FFieldSpec CompatibleNames{"CompatibleNames", EFieldType::FunctionNameList, nullptr, false};
/// Access levels selected for direct methods of a marked class.
inline constexpr std::array<FFieldSpec, 2> ClassFields = {{
    {"ExportPublic", EFieldType::Flag, nullptr, false},
    {"ExportPrivate", EFieldType::Flag, nullptr, false},
}};
/// Fields belonging to API declarations.
inline constexpr auto APIFields = std::to_array<FFieldSpec>({
    {"Scope", EFieldType::Choice, "APIScopes", false},
    {"Thread", EFieldType::Choice, "APIThreads", false, DefaultAPIThread},
    {"Permissions", EFieldType::ChoiceList, "APIPermissions", false},
    {"FullView", EFieldType::ClassNameList, nullptr, false},
    CompatibleNames,
});
/// Fields belonging to Hook declarations.
inline constexpr std::array<FFieldSpec, 6> HookFields = {{
    CompatibleNames,
    {"NoPre", EFieldType::Flag, nullptr, false},
    {"NoOn", EFieldType::Flag, nullptr, false},
    {"NoPost", EFieldType::Flag, nullptr, false},
    {"AllowWrap", EFieldType::Flag, nullptr, false},
    {"AllowModifyResult", EFieldType::Flag, nullptr, false},
}};
/// Fields belonging to Event declarations.
inline constexpr std::array<FFieldSpec, 10> EventFields = {{
    {"SourceScope", EFieldType::Choice, "EventSourceScopes", false, WorldScope},
    {"PublishRule", EFieldType::Choice, "EventPublishRules", false, DefaultEventPublishRule},
    {"UnsubscribeRule", EFieldType::Choice, "EventUnsubscribeRules", false},
    {"PayloadType", EFieldType::StructType, nullptr, false},
    {"ExportId", EFieldType::NonEmptyText, nullptr, false},
    {"Permission", EFieldType::NonEmptyText, nullptr, false},
    {"PublishPermission", EFieldType::NonEmptyText, nullptr, false},
    {"Authority", EFieldType::Choice, "ExtensionAuthorities", false, DefaultAuthority},
    {"HostEndpoint", EFieldType::MemberName, nullptr, false},
    {"HostCommitPayload", EFieldType::MemberName, nullptr, false},
}};
/** @brief Gets the fields specific to a declaration macro.
 * @param Macro Exact spelling of the export macro.
 * @return A view into the static field table, empty for unknown macros.
 */
inline constexpr std::span<const FFieldSpec> FieldsFor(std::string_view Macro)
{
	if (Macro == "MOD_EXPORT_CLASS")
	{
		return ClassFields;
	}
	if (Macro == "MOD_EXPORT_API")
	{
		return APIFields;
	}
	if (Macro == "MOD_EXPORT_EVENT")
	{
		return EventFields;
	}
	if (Macro == "MOD_EXPORT_HOOK")
	{
		return HookFields;
	}
	return {};
}

/** @brief Finds a field in the common and declaration-specific schemas.
 * @param Macro Exact spelling of the export macro.
 * @param Name Case-sensitive field name.
 * @return A pointer into a static schema table, or nullptr.
 */
inline constexpr const FFieldSpec* FindField(std::string_view Macro, std::string_view Name)
{
	if (Macro == "MOD_EXPORT_API" || Macro == "MOD_EXPORT_EVENT")
	{
		for (const FFieldSpec& Field : CommonFields)
		{
			if (Name == Field.Name)
			{
				return &Field;
			}
		}
	}
	for (const FFieldSpec& Field : FieldsFor(Macro))
	{
		if (Name == Field.Name)
		{
			return &Field;
		}
	}
	return nullptr;
}

/** @brief Computes an FNV-1a fingerprint to detect changed snapshot inputs.
 * @param Bytes Byte contents consumed by the operation.
 * @return Uint 64 t result for fingerprint.
 */
inline std::uint64_t Fingerprint(std::string_view Bytes)
{
	std::uint64_t Hash = UINT64_C(14695981039346656037);
	for (unsigned char Byte : Bytes)
	{
		Hash ^= Byte;
		Hash *= UINT64_C(1099511628211);
	}
	return Hash;
}
} // namespace Schema
} // namespace Mod::ExportMetadata
