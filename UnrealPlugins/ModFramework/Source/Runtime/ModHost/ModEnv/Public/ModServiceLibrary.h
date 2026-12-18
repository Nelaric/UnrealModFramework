// Copyright (c) 2026 Nelaric Contributors
/** @file ModServiceLibrary.h
 * @brief Reflected operations used by generated service nodes in cooked Blueprints.
 */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModServiceLibrary.generated.h"

/// Data-only SDK value. No callback, receiver or object pointer is serialized into a buffer.
USTRUCT(BlueprintType)
struct FModServiceBuffer
{
	GENERATED_BODY()

	/// Ordered v1 fields.
	UPROPERTY()
	TArray<uint8> Bytes;

	/// A failed conversion invalidates the entire call.
	UPROPERTY()
	bool bValid = true;
};

/// A provider can retain this capability across frames. Closing the request invalidates every copy.
UCLASS(BlueprintType, MinimalAPI, Transient, meta = (DontUseGenericSpawnObject))
class UModServiceCompletion : public UObject
{
	GENERATED_BODY()

public:
	/// Return a result matching the method's declared output.
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "Mod|Service", meta = (CustomStructureParam = "Value"))
	MODENV_API bool Complete(const int32& Value);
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

/// Internal proxy for an asynchronous typed call. Its delegates run only in the original caller frame.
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

	/// Construct a deferred asynchronous call. The generated node binds both delegates before activation.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API UModServiceRequest* BeginService(const FString& Service, const FString& Method,
	                                                const FString& Signature, const FModServiceBuffer& Arguments);

	/// Submit the request using the currently dispatched receiver.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	MODENV_API void Activate();

	/// Request cancellation from the original consumer. The terminal failure is delivered by ModEnv.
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

/// Only SDK-generated service nodes construct the v1 projection. ModEnv authenticates every request.
UCLASS(MinimalAPI)
class UModServiceLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/// Withdraw an automatic implementation owned by this receiver.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODENV_API bool WithdrawService(const FString& Service);

	/// Capture the current asynchronous provider's completion before scheduling delayed work.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODENV_API UModServiceCompletion* GetServiceCompletion();

	/// Create the empty argument list for a generated node.
	UFUNCTION(BlueprintPure, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API FModServiceBuffer BeginArguments();

	/// Append one pin in the declared wire format.
	UFUNCTION(BlueprintPure, CustomThunk, Category = "Mod|Service",
	          meta = (BlueprintInternalUseOnly = "true", CustomStructureParam = "Value"))
	static MODENV_API FModServiceBuffer AppendValue(const FModServiceBuffer& Arguments, const FString& Type, const int32& Value);
	DECLARE_FUNCTION(execAppendValue);

	/// Read one output pin by its position in the method result.
	UFUNCTION(BlueprintPure, CustomThunk, Category = "Mod|Service",
	          meta = (BlueprintInternalUseOnly = "true", CustomStructureParam = "Value"))
	static MODENV_API void ReadValue(const FModServiceBuffer& Payload, const FString& Layout, int32 Index, int32& Value);
	DECLARE_FUNCTION(execReadValue);

	/// Invoke one synchronous operation.
	UFUNCTION(BlueprintCallable, Category = "Mod|Service", meta = (BlueprintInternalUseOnly = "true"))
	static MODENV_API bool InvokeService(const FString& Service, const FString& Method, const FString& Signature,
	                                    const FModServiceBuffer& Arguments, FModServiceBuffer& Payload);
};
