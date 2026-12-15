// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostExtensionLibrary.h
 * @brief Exposes generated host endpoints to Blueprint graphs.
 * @details Part of the ModEnv module.
 */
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
	/** @brief Executes the generated Hook for a host Blueprint on the game thread.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPoint(UObject* Source, FName Id, float Value, float& Result, bool& bCancelled, bool& bCommitted);

	/** @brief Publishes a generated Event for its declaring Blueprint on the game
	 * thread.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEvent(UObject* Source, FName Id, float Value);

public:
	/** @brief Dispatches the generated double-precision Hook.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point double value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointDouble(UObject* Source, FName Id, double Value, double& Result, bool& bCancelled,
	                             bool& bCommitted);
	/** @brief Publishes the generated double-precision Event.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event double value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventDouble(UObject* Source, FName Id, double Value);

	/** @brief Dispatches the generated signed 32-bit Hook.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point int 32 value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointInt32(UObject* Source, FName Id, int32 Value, int32& Result, bool& bCancelled,
	                            bool& bCommitted);
	/** @brief Publishes the generated signed 32-bit Event.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event int 32 value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventInt32(UObject* Source, FName Id, int32 Value);

	/** @brief Dispatches the generated signed 64-bit Hook.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point int 64 value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointInt64(UObject* Source, FName Id, int64 Value, int64& Result, bool& bCancelled,
	                            bool& bCommitted);
	/** @brief Publishes the generated signed 64-bit Event.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event int 64 value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventInt64(UObject* Source, FName Id, int64 Value);

	/** @brief Dispatches the generated Boolean Hook.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point bool value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointBool(UObject* Source, FName Id, bool Value, bool& Result, bool& bCancelled, bool& bCommitted);
	/** @brief Publishes the generated Boolean Event.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event bool value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventBool(UObject* Source, FName Id, bool Value);

	/** @brief Dispatches the generated unsigned-byte Hook.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point byte value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointByte(UObject* Source, FName Id, uint8 Value, uint8& Result, bool& bCancelled,
	                           bool& bCommitted);
	/** @brief Publishes the generated unsigned-byte Event.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event byte value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventByte(UObject* Source, FName Id, uint8 Value);

	/// Dispatches a struct Hook through reflected, matching Blueprint pins.
	UFUNCTION(BlueprintCallable, CustomThunk,
	          meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source",
	                  CustomStructureParam = "Value,Result"))
	/** @brief Dispatches a struct Hook through reflected, matching Blueprint pins.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point struct value produced by the operation.
	 */
	static int32 HookPointStruct(UObject* Source, FName Id, const int32& Value, int32& Result, bool& bCancelled,
	                             bool& bCommitted);
	/// VM thunk that reads a reflected struct before invoking the Hook.
	DECLARE_FUNCTION(execHookPointStruct);

	/// Publishes a copied struct obtained from the Blueprint VM's input pin.
	UFUNCTION(BlueprintCallable, CustomThunk,
	          meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source", CustomStructureParam = "Value"))
	/** @brief Publishes a copied struct obtained from the Blueprint VM's input
	 * pin.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for the generated API and extension runtime.
	 * @return Publish event struct value produced by the operation.
	 */
	static int32 PublishEventStruct(UObject* Source, FName Id, const int32& Value);
	/// VM thunk that copies the struct input into the published event payload.
	DECLARE_FUNCTION(execPublishEventStruct);

	/** @brief Dispatches a generated Hook with an object value.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Object supplied to the mod host extension library.
	 * @param Result Result record associated with the operation.
	 * @param bCancelled Whether the operation ended through cancellation.
	 * @param bCommitted Whether the operation produced a committed result.
	 * @return Hook point object value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 HookPointObject(UObject* Source, FName Id, UObject* Value, UObject*& Result, bool& bCancelled,
	                             bool& bCommitted);
	/** @brief Publishes a generated Event with a weak object payload.
	 * @param Source Source supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Value Object supplied to the mod host extension library.
	 * @return Publish event object value produced by the operation.
	 */
	UFUNCTION(BlueprintCallable, meta = (BlueprintInternalUseOnly = "true", DefaultToSelf = "Source"))
	static int32 PublishEventObject(UObject* Source, FName Id, UObject* Value);
};
