// Copyright (c) 2026 Nelaric Contributors
/** @file APIType.h
 * @brief Represents the type identities used by generated API bindings.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Associates the host C++ type with its supported public representation.
struct APIType
{
	/// Values used to distinguish kind in declaration generation.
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

	/// Records the kind selected for the API type.
	EKind Kind = EKind::Void;
	/// Records the C++ selected for the API type.
	std::string Cpp;
	/// Records the public selected for the API type.
	std::string Public;
	/// Records the object selected for the API type.
	std::string Object;
	/// Records the host include selected for the API type.
	std::string HostInclude;
	/// Records the engine module selected for the API type.
	std::string EngineModule;
	/// Records the engine include selected for the API type.
	std::string EngineInclude;
	/// Flag consulted when handling const in the API type.
	bool bConst = false;
};
} // namespace Mod::HeaderTool
