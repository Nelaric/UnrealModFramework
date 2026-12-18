// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionLibrary.h
 * @brief Exposes registration and dispatch operations to Mod Blueprints.
 * @details Part of the ModEnv module.
 */
#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModExtensionLibrary.generated.h"

class UModBehavior;
class UModInstance;

/// Receives a published event on its Mod behavior.
DECLARE_DYNAMIC_DELEGATE(FModBehaviorEvent);

/// Selects the effect of a typed Blueprint Hook override.
UENUM(BlueprintType)
enum class EModHookAction : uint8
{
	/// Preserve the input or the result returned by Next.
	Continue,
	/// Use the output pin according to the current Hook stage.
	Replace,
	/// End an authorized Pre Hook with the supplied output.
	Cancel
};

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

	/// Lookup identity of this entry in Mod loading and mounting.
	UPROPERTY()
	FName Id;
	/// Records the generation selected for the mod extension token.
	UPROPERTY()
	uint64 Generation = 0;
	/// Records the serial selected for the mod extension token.
	UPROPERTY()
	uint64 Serial = 0;
};

/// Read-only object tokens valid only for the callback that supplied them.
USTRUCT(BlueprintType)
struct FModPayloadObject
{
	GENERATED_BODY()

	/// Identifier used by the mod payload object to match the view.
	UPROPERTY()
	FName ViewId;
	/// Records the context selected for the mod payload object.
	UPROPERTY()
	uint64 Context = 0;
	/// Records the object selected for the mod payload object.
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
	static MODENV_API int32 RegisterModExtension(UModInstance* Owner, FName Id, FName Key, FName Function,
	                                                EModExtensionStage Stage, EModExtensionOperation Operation,
	                                                int32 Priority, const TArray<FString>& Before,
	                                                const TArray<FString>& After, float CancelValue,
	                                                FModExtensionToken& Token);

	/** @brief Requests unsubscription on the game thread.
	 * @param Owner The Mod that owns the subscription.
	 * @param Token The token returned by registration.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Extension")
	static MODENV_API void UnregisterModExtension(UModInstance* Owner, const FModExtensionToken& Token);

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
	static MODENV_API int32 ProvideModService(UModInstance* Owner, FName Id, FName TypeId, const FString& Signature,
	                                             const FString& Version, FName Permission, UObject* Instance);

	/** @brief Withdraws a service owned by the current Mod.
	 * @param Owner Host-created Mod instance that published the service.
	 * @param Id Service ID in the owner's World.
	 * @details Dispatches on the Game Thread. Consumers lose the binding
	 * when the host revokes access to the named service.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Service")
	static MODENV_API void WithdrawModService(UModInstance* Owner, FName Id);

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
	static MODENV_API bool AcquireModService(UModInstance* Owner, FName Id, FName TypeId, const FString& Signature,
	                                            int64& Context, int64& Object);

	/** @brief Continues the current wrapping Hook with its existing input.
	 * @param Owner The behavior instance running the Hook.
	 * @return Zero on success, a host error, or -1 if dispatch is absent.
	 * @pre Call exactly once, on the Game Thread in the active On wrapper.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Behavior", meta = (DefaultToSelf = "Owner"))
	static MODENV_API int32 NextModHook(UObject* Owner);

public:
	/** @brief Registers an override against its published behavior contract.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param Function Function supplied for the current operation.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param SourceType Source type supplied for the current operation.
	 * @return Register mod behavior value produced by the operation.
	 */
	static MODENV_API int32 RegisterModBehavior(UObject& Owner, FName Id, const TCHAR* Signature, FName Function,
	                                               EModExtensionStage Stage, FName SourceType);

	/** @brief Borrows the current callback's source through a published World
	 * interface.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param OutSource Destination for the source.
	 * @return Whether the mod extension library accepted the requested operation.
	 */
	static MODENV_API bool GetModBehaviorSource(UObject& Owner, FName TypeId, const TCHAR* Signature,
	                                               FModPayloadObject& OutSource);

	/** @brief Finds an object or player provider allowed by the World policy.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Alias Alias supplied for the current operation.
	 * @param TypeId Published type identifier used to select the matching
	 * contract.
	 * @param bPlayerProvider Whether to apply the player provider behavior.
	 * @param Context Context supplied for the current operation.
	 * @param Object Object supplied for the current operation.
	 * @return Whether the mod extension library accepted the requested operation.
	 */
	static bool FindBehaviorObject(UObject& Owner, FName Alias, FName TypeId, bool bPlayerProvider, uint64& Context,
	                               uint64& Object);
	/** @brief Binds a delegate through the World extension dispatcher.
	 * @param Behavior Behavior supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @param Signature Generated signature used to check contract compatibility.
	 * @param SourceType Source type supplied for the current operation.
	 * @param Delegate Delegate supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 * @return Bind behavior event value produced by the operation.
	 */
	static int32 BindBehaviorEvent(UModBehavior& Behavior, FName Id, const TCHAR* Signature, FName SourceType,
	                               const FModBehaviorEvent& Delegate, FModExtensionToken& Token);
	/** @brief Unsubscribes a delegate owned by the behavior.
	 * @param Behavior Behavior supplied for the current operation.
	 * @param Token Token supplied for the current operation.
	 */
	static void UnbindBehaviorEvent(UModBehavior& Behavior, const FModExtensionToken& Token);

	/// Framework callbacks that forward loader operations to the World host.
	struct FBridge
	{
		/// Callback through which the bridge performs register.
		int32 (*Register)(UModInstance&, FName, FName, FName, EModExtensionStage, EModExtensionOperation, int32,
		                  const TArray<FString>&, const TArray<FString>&, float, FModExtensionToken&);
		/// Callback through which the bridge performs unregister.
		void (*Unregister)(UModInstance&, const FModExtensionToken&);
		/// Callback through which the bridge performs provide.
		int32 (*Provide)(UModInstance&, FName, FName, const FString&, const FString&, FName, UObject*);
		/// Callback through which the bridge performs withdraw.
		void (*Withdraw)(UModInstance&, FName);
		/// Callback through which the bridge performs register behavior.
		int32 (*RegisterBehavior)(UObject&, FName, const TCHAR*, FName, EModExtensionStage, FName);
		/// Callback through which the bridge performs behavior source.
		bool (*BehaviorSource)(UObject&, FName, const TCHAR*, FModPayloadObject&);
		/// Callback through which the bridge performs continue behavior.
		int32 (*ContinueBehavior)(UObject&);
		/// Callback through which the bridge performs find object.
		bool (*FindObject)(UObject&, FName, FName, bool, uint64&, uint64&);
		/// Callback through which the bridge performs bind event.
		int32 (*BindEvent)(UModBehavior&, FName, const TCHAR*, FName, const FModBehaviorEvent&, FModExtensionToken&);
		/// Callback through which the bridge performs unbind event.
		void (*UnbindEvent)(UModBehavior&, const FModExtensionToken&);
	};
	/** @brief Installs Game Thread callbacks. Null entries clear them.
	 * @param Bridge Bridge supplied for the current operation.
	 */
	static MODENV_API void SetBridge(FBridge Bridge);
};
