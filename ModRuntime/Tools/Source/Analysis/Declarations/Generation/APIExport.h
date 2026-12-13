// Copyright (c) 2026 Nelaric Contributors
/** @file APIExport.h
 * @brief Defines the resolved API export model consumed by code generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Associates the host C++ type with its supported public representation.
struct APIType
{
	/// Marshaling category shared by the native and UObject bridges.
	enum class EKind
	{
		/// The operation does not return a value.
		Void,
		/// A scalar value passed across the generated interface.
		Scalar,
		/// A string accepted as an input to the generated call.
		StringInput,
		/// An object exposed through an authorized reference.
		Object,
		/// An object supplied as an input to the generated call.
		ObjectInput
	};

	/// Selects how the value is represented and validated at the boundary.
	EKind Kind = EKind::Void;
	/// Spelling used in the original host declaration.
	std::string Cpp;
	/// Type spelling exposed to the author SDK.
	std::string Public;
	/// Canonical object type referenced by an object view.
	std::string Object;
	/// Header required by the host-side bridge for this type.
	std::string HostInclude;
	/// Module that owns an engine type used by the view.
	std::string EngineModule;
	/// Engine header used when the type is exposed to SDK code.
	std::string EngineInclude;
	/// Retains const qualification for the referenced host object.
	bool bConst = false;
};

/// A named exported argument with its resolved host and public type.
struct APIParameter
{
	/// Argument spelling from the declaration or Blueprint metadata.
	std::string Name;
	/// Host and public forms of the same argument.
	APIType Type;
};

/// The reflected argument name, property kind and invocation role.
struct BlueprintParameter
{
	/// Property name used to locate the reflected argument.
	std::string Name;
	/// Reflected FProperty class used when binding the receiver.
	std::string PropertyClass;
	/// Distinguishes input properties from a return property.
	std::string Role;
};

/// Resolved reflection metadata for invoking a Blueprint function.
struct BlueprintFunction
{
	/// Reflected parameters in the generated invocation order.
	std::vector<BlueprintParameter> Parameters;
	/// Slot in the type's generated Blueprint call descriptor table.
	std::size_t Index = 0;
};

/** @brief Physical offsets in the declaring header, used only for the host
 * compilation copy.
 */
struct PrivateMemberAccess
{
	/// Position immediately before the closing brace of the owning class.
	std::size_t CloseBrace;
	/// Position after the class terminator, in the same namespace as the class.
	std::size_t AfterDeclaration;
};

/// One exported member with stable identity, signature and permissions.
struct APIExport
{
	/// Authored export marker used for metadata and any diagnostics.
	ExportMacro Macro;
	/// Host module that owns the published view.
	std::string Module;
	/// Canonical C++ type key for the published receiver view.
	std::string Owner;
	/// Type that declares the member, including for inherited FullView calls.
	std::string DeclaringType;
	/// Name of the underlying host or Blueprint member.
	std::string Name;
	/// Public spelling, which may be a compatible former name.
	std::string ExportName;
	/// Source label attached to export name and signature diagnostics.
	std::string NameLocation;
	/// Stable export identity used in generated contracts and native calls.
	std::string Id;
	/// Contract version associated with this export.
	std::string Version;
	/// Caller scope in which the receiver can be bound.
	std::string Scope;
	/// Grants required by the generated call bridge.
	std::vector<std::string> Permissions;
	/// Return value marshaling from the host to the SDK.
	APIType Return;
	/// Arguments in the order required by the declared signature.
	std::vector<APIParameter> Parameters;
	/// Canonical signature used for identity and compatibility checks.
	std::string SourceSignature;
	/// libclang USR used to identify the underlying declaration.
	std::string DeclarationUsr;
	/// Generated symbol corresponding to the published export identity.
	std::string Symbol;
	/// Reflected invocation metadata when dispatch uses a Blueprint function.
	std::optional<BlueprintFunction> Blueprint;
	/// Whether the host member can be called through a read-only view.
	bool bConst = false;
	/// Preserves the host declaration's exception specification.
	bool bNoexcept = false;
	/// Marks members exposed by a FullView rather than individually.
	bool bFullViewMember = false;
	/// Host C++ declaration participates in Unreal reflection.
	bool bReflected = false;
	/** @brief True when the API has no explicit method marker and was selected
	 * by its class.
	 */
	bool bClassMember = false;
	/** @brief Only populated for a private method selected by an explicit
	 * ExportPrivate policy.
	 */
	std::optional<PrivateMemberAccess> PrivateAccess;
};
} // namespace Mod::HeaderTool
