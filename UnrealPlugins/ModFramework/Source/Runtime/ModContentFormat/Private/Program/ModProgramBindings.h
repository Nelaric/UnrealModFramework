// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramBindings.h
 * @brief Looks up field and function signatures without creating UObjects.
 */
#pragma once

#include "Program/ModProgramData.h"

class FJsonObject;

/// Checked native schema bindings specific to the current SDK.
namespace ModContent::Program
{
/// A lazy view over the native symbols a given package actually uses.
class FBindings
{
public:
	/** @brief Borrows the host reflection map for a single package.
	 * @param Source Validated package containing the imported symbols.
	 * @param Reflection Authenticated reflectionSchemas object of the SDK.
	 * @pre Both inputs must outlive this lookup and its cached entries.
	 */
	FBindings(const FPortablePackage& Source, const FJsonObject& Reflection);

	/** @brief Checks the root property and its nested container depth.
	 * @param Owner Imported struct reference.
	 * @param Path Symbols ordered from inside to outside.
	 * @param RequireBool True for bitfield writes.
	 * @return True when the field is exposed by its native owner.
	 */
	bool Field(int32 Owner, TConstArrayView<FSymbol> Path, bool RequireBool);

	/** @brief Counts operands for a statically bound native function.
	 * @param Target Imported function reference.
	 * @param Op Kismet invocation opcode.
	 * @param Out Receives parameter count or INDEX_NONE for an asset.
	 * @return False if the function kind or flags conflict with the opcode.
	 */
	bool Parameters(int32 Target, uint8 Op, int32& Out);

	/** @brief Counts non-transient attributes in a native struct.
	 * @param Target Imported struct reference.
	 * @param Out Receives initializer arity or INDEX_NONE for an asset.
	 * @return True on a complete and bounded inheritance chain.
	 */
	bool Members(int32 Target, int32& Out);

private:
	/** @brief Forms a checked Unreal object path, preserving case.
	 * @param Reference Import in the validated package.
	 * @param Out Receives the fully qualified name.
	 * @return False for an oversized name.
	 */
	bool ImportPath(int32 Reference, FString& Out) const;

	/// Cached shape of one field declared on a native owner.
	struct FPropertyInfo
	{
		/// Canonical property type including nested arguments.
		FString Type;
		/// Serialized property flags.
		uint64 Flags = 0;
		/// Fixed array extent.
		int32 Dimension = 0;
	};

	/// Only used when this type is accessed by bytecode operands.
	struct FSchema
	{
		/// Native kind, Class, Struct or Function.
		FString Kind;
		/// Supertype, empty for the inheritance root.
		FString Super;
		/// Function flags, zero for other kinds.
		uint32 Flags = 0;
		/// Declared fields including parameters, excluding inherited fields.
		TMap<FString, FPropertyInfo> Fields;
	};

	/** @brief Parses a native schema on its first use by a program.
	 * @param Path Fully qualified, case-preserving native type path.
	 * @return A borrowed entry until the next insertion or null on error.
	 */
	const FSchema* ReadSchema(const FString& Path);

	/// Already validated portable graph.
	const FPortablePackage& Package;
	/// Authenticated reflectionSchemas map from the host SDK.
	const FJsonObject& Schemas;
	/// Types observed by the current package.
	TMap<FString, FSchema> Types;
};
} // namespace ModContent::Program
