// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostExtensionLibrary.h */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModHostExtensionLibrary.generated.h"

/** @brief Cooked dispatch entry points for generated host Blueprints.
 * @details Pass the declaration name without a channel prefix. The
 * helper selects the Hook or Event channel in the source's World.
 *
 * @par Results
 * Results are usable on success. A Hook can also report committed
 * effects on failure. A queued Event's success means acceptance.
 */
UCLASS(MinimalAPI)
class UModHostExtensionLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/// Executes the generated Hook for a host Blueprint on the game thread.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPoint(UObject* Source, FName Id, float Value, float& Result, bool& bCancelled, bool& bCommitted);

	/// Publishes a generated Event for its declaring Blueprint on the game thread.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEvent(UObject* Source, FName Id, float Value);

public:
	/// Dispatches the generated double-precision Hook.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointDouble(UObject* Source, FName Id, double Value, double& Result, bool& bCancelled,
	                             bool& bCommitted);
	/// Publishes the generated double-precision Event.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventDouble(UObject* Source, FName Id, double Value);

	/// Dispatches the generated signed 32-bit Hook.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointInt32(UObject* Source, FName Id, int32 Value, int32& Result, bool& bCancelled,
	                            bool& bCommitted);
	/// Publishes the generated signed 32-bit Event.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventInt32(UObject* Source, FName Id, int32 Value);

	/// Dispatches the generated signed 64-bit Hook.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointInt64(UObject* Source, FName Id, int64 Value, int64& Result, bool& bCancelled,
	                            bool& bCommitted);
	/// Publishes the generated signed 64-bit Event.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventInt64(UObject* Source, FName Id, int64 Value);

	/// Dispatches the generated Boolean Hook.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointBool(UObject* Source, FName Id, bool Value, bool& Result, bool& bCancelled, bool& bCommitted);
	/// Publishes the generated Boolean Event.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventBool(UObject* Source, FName Id, bool Value);

	/// Dispatches the generated unsigned-byte Hook.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointByte(UObject* Source, FName Id, uint8 Value, uint8& Result, bool& bCancelled,
	                           bool& bCommitted);
	/// Publishes the generated unsigned-byte Event.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventByte(UObject* Source, FName Id, uint8 Value);

	/// Dispatches a struct Hook through reflected, matching Blueprint pins.
	UFUNCTION(BlueprintCallable, CustomThunk,
	          meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source",
	                  CustomStructureParam = "Value,Result"))
	static int32 HookPointStruct(UObject* Source, FName Id, const int32& Value, int32& Result, bool& bCancelled,
	                             bool& bCommitted);
	DECLARE_FUNCTION(execHookPointStruct);

	/// Publishes a copied struct obtained from the Blueprint VM's input pin.
	UFUNCTION(BlueprintCallable, CustomThunk,
	          meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source", CustomStructureParam = "Value"))
	static int32 PublishEventStruct(UObject* Source, FName Id, const int32& Value);
	DECLARE_FUNCTION(execPublishEventStruct);

	/// Dispatches a generated Hook with an object value.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointObject(UObject* Source, FName Id, UObject* Value, UObject*& Result, bool& bCancelled,
	                             bool& bCommitted);
	/// Publishes a generated Event with a weak object payload.
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventObject(UObject* Source, FName Id, UObject* Value);
};
