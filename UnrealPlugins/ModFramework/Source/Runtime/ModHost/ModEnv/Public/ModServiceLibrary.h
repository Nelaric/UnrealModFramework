// Copyright (c) 2026 Nelaric Contributors
/** @file ModServiceLibrary.h
 * @brief Reflected operations used by generated service nodes in cooked
 * Blueprints.
 */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModServiceLibrary.generated.h"

/// A non-owning service registration. Copies expire with the provider.
USTRUCT(BlueprintType)
struct MODENV_API FModServiceHandle
{
	GENERATED_BODY()

	/// Scoped registration identity, never restored from a saved asset.
	UPROPERTY(Transient)
	uint64 Registration = 0;
};

/** @brief Data-only SDK value. No callback, receiver or object pointer is
 * serialized into a buffer.
 */
USTRUCT(BlueprintType)
struct FModServiceBuffer
{
	GENERATED_BODY()

	/// Bound registration for this invocation only.
	UPROPERTY(Transient)
	FModServiceHandle Target;

	/// Ordered v1 fields.
	UPROPERTY()
	TArray<uint8> Bytes;

	/// A failed conversion invalidates the entire call.
	UPROPERTY()
	bool bValid = true;
};

/** @brief A provider can retain this capability across frames. Closing the
 * request invalidates every copy.
 */
UCLASS(BlueprintType, MinimalAPI, Transient, meta = (DontUseGenericSpawnObject))
class UModServiceCompletion : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Return a result matching the method's declared output.
	 * @param Value Typed value from the generated Blueprint pin.
	 * @return True when the result was accepted exactly once.
	 */
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "Mod|Service", meta = (CustomStructureParam = "Value"))
	MODENV_API bool Complete(const int32& Value);
	/// Decode the typed result supplied by the provider.
	DECLARE_FUNCTION(execComplete);

	/// Complete a method whose declared output is void.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	MODENV_API bool CompleteWithoutValue();

	/// Finish the pending call without returning a value.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	MODENV_API bool Fail();

	/// Bound by the host to one request only.
	TFunction<bool(bool, TConstArrayView<uint8>)> Respond;
	/// Encodes a typed result using the admitted output declaration.
	TFunction<bool(const FProperty&, void*, TArray<uint8>&)> Encode;
};

/// Terminal result delivered by the environment exactly once.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FModServiceResponse, const FModServiceBuffer&, Payload);

/** @brief Internal proxy for an asynchronous typed call. Its delegates run
 * only in the original caller frame.
 */
UCLASS(BlueprintType, MinimalAPI, Transient, meta = (DontUseGenericSpawnObject, ExposedAsyncProxy = "Request"))
class UModServiceRequest : public UObject
{
	GENERATED_BODY()

public:
	/// Successful terminal response.
	UPROPERTY(BlueprintAssignable)
	FModServiceResponse Completed;

	/// Rejected, cancelled or failed request.
	UPROPERTY(BlueprintAssignable)
	FModServiceResponse Failed;

	/** @brief Construct a deferred asynchronous call. The generated node binds
	 * both delegates before activation.
	 * @param Arguments Arguments in declared parameter order.
	 * @param Method Name of the published service method.
	 * @param Service Published name of the service.
	 * @param Signature Exact method signature from the public contract.
	 * @return A deferred proxy, or null outside a receiver frame.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API UModServiceRequest* BeginService(const FString& Service, const FString& Method,
	                                                   const FString& Signature, const FModServiceBuffer& Arguments);

	/// Submit the request using the currently dispatched receiver.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	MODENV_API void Activate();

	/** @brief Request cancellation from the original consumer. The terminal
	 * failure is delivered by ModEnv.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	MODENV_API bool Cancel();

private:
	uint64 Ticket = 0;
	TWeakObjectPtr<UObject> Receiver;
	FString NameId;
	FString MethodId;
	FString SignatureId;
	FModServiceBuffer Input;
};

/** @brief Only SDK-generated service nodes construct the v1 projection.
 * ModEnv authenticates every request.
 */
UCLASS(MinimalAPI)
class UModServiceLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @brief Withdraw an automatic implementation owned by this receiver.
	 * @param Service Published name of the service.
	 * @return True if this receiver owned the withdrawn binding.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODENV_API bool WithdrawService(const FString& Service);

	/** @brief Capture the current asynchronous provider's completion before
	 * scheduling delayed work.
	 * @return A request capability, or null outside async delivery.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODENV_API UModServiceCompletion* GetServiceCompletion();

	/** @brief Acquire a checked, non-owning service handle.
	 * @param Service Binding name of the declared dependency.
	 * @param Signature Hash of the entire interface.
	 * @param Handle Receives the current registration, empty on failure.
	 * @return True if the registered provider can serve this caller.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API bool ResolveService(const FString& Service, const FString& Signature, FModServiceHandle& Handle);

	/** @brief Create the empty argument list for a generated node.
	 * @param Handle Registration retained by the consumer.
	 * @param bBound True when the author connected the handle pin.
	 * @return An empty buffer, invalid if a connected handle is empty.
	 */
	UFUNCTION(BlueprintPure, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API FModServiceBuffer BeginArguments(FModServiceHandle Handle, bool bBound);

	/** @brief Append one pin in the declared wire format.
	 * @param Arguments Arguments in declared parameter order.
	 * @param Type Declared wire type of the value.
	 * @param V Typed value from the generated Blueprint pin.
	 * @return The updated buffer, invalid on conversion failure.
	 */
	UFUNCTION(BlueprintPure, CustomThunk, Category = Mod, meta = (BlueprintInternalUseOnly, CustomStructureParam = "V"))
	static MODENV_API FModServiceBuffer AppendValue(const FModServiceBuffer& Arguments, const FString& Type,
	                                                const int32& V);
	/// Encode the generated input pin without copying its property layout.
	DECLARE_FUNCTION(execAppendValue);

	/** @brief Read one output pin by its position in the method result.
	 * @param Index Ordinal of the requested field.
	 * @param Layout Ordered wire types of the flattened result.
	 * @param Payload Encoded response fields.
	 * @param V Typed value from the generated Blueprint pin.
	 */
	UFUNCTION(BlueprintPure, CustomThunk, Category = Mod, meta = (BlueprintInternalUseOnly, CustomStructureParam = "V"))
	static MODENV_API void ReadValue(const FModServiceBuffer& Payload, const FString& Layout, int32 Index, int32& V);
	/// Decode the selected output pin using the published layout.
	DECLARE_FUNCTION(execReadValue);

	/** @brief Invoke one synchronous operation.
	 * @param Arguments Arguments in declared parameter order.
	 * @param Method Name of the published service method.
	 * @param Payload Encoded response fields.
	 * @param Service Published name of the service.
	 * @param Signature Exact method signature from the public contract.
	 * @return True if the service returned a complete response.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API bool InvokeService(const FString& Service, const FString& Method, const FString& Signature,
	                                     const FModServiceBuffer& Arguments, FModServiceBuffer& Payload);
};
