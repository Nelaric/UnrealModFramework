// Copyright (c) 2026 Nelaric Contributors
/** @file ModAPIBlueprint.h
 * @brief Reflection metadata and checked invocation for Blueprint exports.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "ModAPIResult.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FProperty;
class UClass;
class UFunction;
class UScriptStruct;
class UObject;

namespace Mod::API
{
/// Parameter roles supported by synchronous Blueprint exports.
enum class EBlueprintParameter : uint8
{
	/// An input supplied by the generated caller.
	Input,
	/// A value written through a Blueprint result pin.
	Output,
	/// The Unreal function return property.
	Return,
};

/// A generated parameter description independent of its compiled byte offset.
struct FBlueprintParameter
{
	/// Property name in the compiled function.
	FName Name;
	/// Exact Unreal property class, such as FloatProperty.
	FName PropertyClass;
	/// Parameter direction and result convention.
	EBlueprintParameter Role;
	/// Exact reflected type path for a projected parameter.
	FName TypePath = NAME_None;

	/** @brief Compares the associated blueprint parameter values.
	 * @param Other Other supplied for the current operation.
	 * @return Whether the blueprint parameter accepted the requested operation.
	 */
	bool operator==(const FBlueprintParameter& Other) const = default;
};

/// One Blueprint function and its expected reflected parameter list.
struct FBlueprintFunction
{
	/// The compiled function name in the declaring class.
	FName Name;
	/// Module-owned parameter descriptions in reflection order.
	TConstArrayView<FBlueprintParameter> Parameters;
};

/** @brief A checked Blueprint function and its reflected parameters.
 * @par Lifetime
 * The binding expires when the function is replaced or the reflection
 * generation is invalidated. Use these bindings on the Game Thread.
 */
class MODAPI_API FBlueprintCall
{
public:
	/** @brief Describes a synchronous Blueprint function on the game thread.
	 * @param Function The compiled Blueprint function.
	 * @param bProjected Whether to allow supported struct and object views.
	 * @param ObjectView Optional host-owned opaque object projection allowed
	 * for this binding.
	 * @return Ordered parameters or a thread or signature error.
	 */
	static TModResult<TArray<FBlueprintParameter>> Describe(const UFunction& Function, bool bProjected = false,
	                                                        const UScriptStruct* ObjectView = nullptr);

public:
	/** @brief Matches a compiled function and override to the export shape.
	 * @param DeclaringClass Class that owns the published function.
	 * @param ActualClass Live target class or a subclass with an override.
	 * @param Expected Published function name and ordered parameter shapes.
	 * @param bProjected Whether to allow supported struct and object views.
	 * @param ObjectView Optional host-owned opaque object projection allowed
	 * for this binding.
	 * @return A checked call or a thread, lifetime or signature error.
	 */
	static TModResult<TSharedPtr<const FBlueprintCall>> Bind(UClass& DeclaringClass, UClass& ActualClass,
	                                                         const FBlueprintFunction& Expected,
	                                                         bool bProjected = false,
	                                                         const UScriptStruct* ObjectView = nullptr);
	/** @brief Invalidates cached reflected calls for the current generation.
	 * @pre Call on the Game Thread.
	 */
	static void Invalidate();
	/** @brief Whether the reflected function and its generation are still current.
	 * @return True when the current condition holds.
	 */
	bool IsCurrent() const;
	/** @brief Borrows a parameter property from the checked function.
	 * @param Index Index in the ordered generated parameter description.
	 * @pre The call is current and Index is in range.
	 * @return Property valid for the current reflection generation.
	 */
	const FProperty* GetParameter(int32 Index) const
	{
		return Properties[Index];
	}
	/** @brief Runs the checked function with temporary parameter storage.
	 * @pre The caller validated Target and is on the Game Thread.
	 * @param Target Authorized object compatible with the bound function.
	 * @param Write Initializes inputs before ProcessEvent.
	 * @param Read Copies results only if the reflection binding stays live.
	 * @return None on success or BindingExpired. The function may have run
	 * before an invalidation is detected while reading results.
	 */
	EError Process(UObject& Target, TFunctionRef<void(void*)> Write, TFunctionRef<void(const void*)> Read) const;

private:
	/// Weak Unreal object reference for the function in the blueprint call.
	TWeakObjectPtr<UFunction> Function;
	/// Collection of properties tracked by the blueprint call.
	TArray<const FProperty*> Properties;
	/// Records the generation selected for the blueprint call.
	uint64 Generation = 0;
};
} // namespace Mod::API
