// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionLibrary.h */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModExtensionLibrary.generated.h"

class UModBehavior;
class UModInstance;

/// Receives a published event on its Mod behavior.
DECLARE_DYNAMIC_DELEGATE(FModBehaviorEvent);

/// A game-thread callback stage in the World extension bus.
UENUM(BlueprintType)
enum class EModExtensionStage : uint8
{
	/// Before original execution.
	Pre,
	/// After successful execution.
	Post,
	/// A read-only notification.
	Event,
	/// Replaces the original operation through a typed Mod function.
	On,
};

/// A requested modification of one generated Hook value.
UENUM(BlueprintType)
enum class EModExtensionOperation : uint8
{
	/// Observation only.
	Observe,
	/// Replaces the next input.
	ModifyInputs,
	/// Returns a cancellation result.
	Cancel,
	/// Replaces the returned value.
	ModifyResult,
	/// Supplies the sole Core replacement.
	Replace,
};

/// Opaque subscription identity scoped to its issuing Mod and World.
USTRUCT(BlueprintType)
struct FModExtensionToken
{
	GENERATED_BODY()

	UPROPERTY()
	FName Id;
	UPROPERTY()
	uint64 Generation = 0;
	UPROPERTY()
	uint64 Serial = 0;
};

/// Read-only object tokens valid only for the callback that supplied them.
USTRUCT(BlueprintType)
struct FModPayloadObject
{
	GENERATED_BODY()

	UPROPERTY()
	FName ViewId;
	UPROPERTY()
	uint64 Context = 0;
	UPROPERTY()
	uint64 Object = 0;
};

/// Registers generated extension callbacks for cooked Mod Blueprints.
UCLASS(MinimalAPI)
class UModExtensionLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** @brief Registers a synchronous function on the game thread.
	 * @param Owner The host-created Mod instance.
	 * @param Id Stable generated Hook or Event ID.
	 * @param Key Stable identifier within the owner and stage.
	 * @param Function Name of the matching Blueprint function.
	 * @param Stage Pre, Post, On, or Event.
	 * @param Operation The requested change or observation.
	 * @param Priority Lower values run first when unconstrained.
	 * @param Before Mod IDs this callback precedes.
	 * @param After Mod IDs that precede this callback.
	 * @param CancelValue The complete result on cancellation.
	 * @param Token Receives the subscription token on success.
	 * @return Zero on success, a host error, or -1 if the call lacks a
	 * valid owner, Game Thread context or installed bridge.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Extension")
	static MODLOADER_API int32 RegisterModExtension(UModInstance* Owner, FName Id, FName Key, FName Function,
	                                                EModExtensionStage Stage, EModExtensionOperation Operation,
	                                                int32 Priority, const TArray<FString>& Before,
	                                                const TArray<FString>& After, float CancelValue,
	                                                FModExtensionToken& Token);

	/** @brief Requests unsubscription on the game thread.
	 * @param Owner The Mod that owns the subscription.
	 * @param Token The token returned by registration.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Extension")
	static MODLOADER_API void UnregisterModExtension(UModInstance* Owner, const FModExtensionToken& Token);

	/** @brief Provides a named World service during On Mod Register.
	 * @param Owner The host-created instance that owns the provider.
	 * @param Id The service ID declared by consuming packages.
	 * @param TypeId The generated World interface ID.
	 * @param Signature The interface's generated service signature.
	 * @param Version The provided service version in major.minor.patch form.
	 * @param Permission Host grant for the provider and consumers, or None.
	 * @param Instance The service object implementing the generated interface.
	 * @return Zero on success, a host error, or -1 if the call lacks a
	 * valid owner, Game Thread context or installed bridge.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODLOADER_API int32 ProvideModService(UModInstance* Owner, FName Id, FName TypeId, const FString& Signature,
	                                             const FString& Version, FName Permission, UObject* Instance);

	/** @brief Withdraws a service owned by the current Mod.
	 * @param Owner Host-created Mod instance that published the service.
	 * @param Id Service ID in the owner's World.
	 * @details Dispatches on the Game Thread. Consumers lose the binding
	 * when the host revokes access to the named service.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODLOADER_API void WithdrawModService(UModInstance* Owner, FName Id);

	/** @brief Acquires a declared service for generated SDK calls.
	 * @param Owner The current Mod instance.
	 * @param Id The service ID declared by the consuming package.
	 * @param TypeId The generated World interface ID.
	 * @param Signature The generated calling table signature.
	 * @param Context Receives the owner-bound context token.
	 * @param Object Receives the revocable service object token.
	 * @return True when this Mod is authorized to use the service.
	 * @post Both opaque output tokens are zero on failure.
	 * @details Use the tokens within the issuing World until revocation.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Extension")
	static MODLOADER_API bool AcquireModService(UModInstance* Owner, FName Id, FName TypeId, const FString& Signature,
	                                            int64& Context, int64& Object);

	/** @brief Continues the current wrapping Hook with its existing input.
	 * @param Owner The behavior instance running the Hook.
	 * @return Zero on success, a host error, or -1 if dispatch is absent.
	 * @pre Call exactly once, on the Game Thread in the active On wrapper.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Behavior", meta = (DefaultToSelf = "Owner"))
	static MODLOADER_API int32 NextModHook(UObject* Owner);

public:
	/// Registers an override against its published behavior contract.
	static MODLOADER_API int32 RegisterModBehavior(UObject& Owner, FName Id, const TCHAR* Signature, FName Function,
	                                               EModExtensionStage Stage, FName SourceType);

	/// Borrows the current callback's source through a published World interface.
	static MODLOADER_API bool GetModBehaviorSource(UObject& Owner, FName TypeId, const TCHAR* Signature,
	                                               FModPayloadObject& OutSource);

	/// Finds an object or player provider allowed by the World policy.
	static bool FindBehaviorObject(UObject& Owner, FName Alias, FName TypeId, bool bPlayerProvider, uint64& Context,
	                               uint64& Object);
	/// Binds a delegate through the World extension dispatcher.
	static int32 BindBehaviorEvent(UModBehavior& Behavior, FName Id, const TCHAR* Signature, FName SourceType,
	                               const FModBehaviorEvent& Delegate, FModExtensionToken& Token);
	/// Unsubscribes a delegate owned by the behavior.
	static void UnbindBehaviorEvent(UModBehavior& Behavior, const FModExtensionToken& Token);

	/// Framework callbacks that forward loader operations to the World host.
	struct FBridge
	{
		int32 (*Register)(UModInstance&, FName, FName, FName, EModExtensionStage, EModExtensionOperation, int32,
		                  const TArray<FString>&, const TArray<FString>&, float, FModExtensionToken&);
		void (*Unregister)(UModInstance&, const FModExtensionToken&);
		int32 (*Provide)(UModInstance&, FName, FName, const FString&, const FString&, FName, UObject*);
		void (*Withdraw)(UModInstance&, FName);
		int32 (*RegisterBehavior)(UObject&, FName, const TCHAR*, FName, EModExtensionStage, FName);
		bool (*BehaviorSource)(UObject&, FName, const TCHAR*, FModPayloadObject&);
		int32 (*ContinueBehavior)(UObject&);
		bool (*FindObject)(UObject&, FName, FName, bool, uint64&, uint64&);
		int32 (*BindEvent)(UModBehavior&, FName, const TCHAR*, FName, const FModBehaviorEvent&, FModExtensionToken&);
		void (*UnbindEvent)(UModBehavior&, const FModExtensionToken&);
	};
	/// Installs Game Thread callbacks. Null entries clear them.
	static MODLOADER_API void SetBridge(FBridge Bridge);
};
