// Copyright (c) 2026 Nelaric Contributors
/** @file ModBehavior.h
 * @brief Defines Blueprint lifecycle callbacks for a mounted Mod.
 * @details Part of the ModEnv module.
 */
#pragma once

#include "ModExtensionLibrary.h"
#include "UObject/Object.h"

#include "ModBehavior.generated.h"

/** @brief Ordering for one implemented Hook or Event. Each entry uses the
 * published Hook or Event name.
 */
USTRUCT(BlueprintType)
struct FModCallbackOrder
{
	GENERATED_BODY()

	/// Lower priorities run first unless the graph imposes an explicit order.
	UPROPERTY(EditDefaultsOnly, Category = "Mod|Order")
	int32 Priority = 0;

	/// Run before these participating Mods.
	UPROPERTY(EditDefaultsOnly, Category = "Mod|Order")
	TArray<FGuid> Before;

	/// Run after these participating Mods.
	UPROPERTY(EditDefaultsOnly, Category = "Mod|Order")
	TArray<FGuid> After;
};

/** @brief A Mod behavior in the World that authorized it.
 * @details A bound wrapper can outlive its binding. Resolve its current
 * target before each call. Callback-borrowed views expire on return.
 */
UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (DontUseGenericSpawnObject))
class UModBehavior : public UObject
{
	GENERATED_BODY()

public:
	/** @brief Per-override order keyed by the published display name, for
	 * example Hook_PreDamage.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Mod|Order")
	TMap<FName, FModCallbackOrder> CallbackOrder;

	/** @brief Requests removal of this behavior's Event subscription on Game
	 * Thread.
	 * @param Token Token supplied for the current operation.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mod|Event")
	MODENV_API void UnbindEvent(const FModExtensionToken& Token);

public:
	/** @brief Returns the owning World until the behavior has been released.
	 * @return World result for world.
	 */
	MODENV_API UWorld* GetWorld() const override;

	/** @brief Dispatch an approved Hook through the generated SDK's typed
	 * projection.
	 * @param Entry Reflected override verified during admission.
	 * @param Input Packed fields of the current call.
	 * @param Action Requested effect, checked by the environment.
	 * @param Output Packed replacement value if requested.
	 * @return False for unrecognized entries or invalid values.
	 */
	virtual bool DispatchHook(FName Entry, TConstArrayView<uint8> Input, EModHookAction& Action, TArray<uint8>& Output)
	{
		return false;
	}

protected:
	/** @brief Resolves a binding or the active callback's source view.
	 * @param TypeId Published type expected for the callback source.
	 * @param Signature Generated signature expected for the source.
	 * @param Context Receives the host context token.
	 * @param Object Receives the corresponding object token.
	 * @return True when the behavior resolves a token pair on Game Thread.
	 * @details The receiving host API checks that the tokens authorize use.
	 */
	MODENV_API bool ResolveBehaviorTarget(FName TypeId, const TCHAR* Signature, uint64& Context, uint64& Object);
	/** @brief Resolves an object argument in the caller's Mod and World.
	 * @param Owner Mod identity expected to own the argument.
	 * @param Argument Behavior representing the bound object.
	 * @param TypeId Expected callback-source type for an unbound argument.
	 * @param Signature Expected callback-source signature.
	 * @param Context Receives the resolved context on success.
	 * @param Object Receives the resolved object token on success.
	 * @return True when scope and target resolution succeed.
	 */
	static MODENV_API bool ResolveBehaviorArgument(UObject& Owner, UModBehavior& Argument, FName TypeId,
	                                               const TCHAR* Signature, uint64& Context, uint64& Object);
	/** @brief Wraps host-issued tokens in a transient World behavior.
	 * @param Class Concrete behavior subclass for the projected type.
	 * @param Owner Mod owner or behavior that identifies the owner.
	 * @param Context Host-issued context token.
	 * @param Object Host-issued object token.
	 * @param bBorrowed Whether the binding follows a callback lifetime.
	 * @return A wrapper in the owner's live World, or null for bad inputs
	 * or when called off the Game Thread.
	 */
	static MODENV_API UModBehavior* MakeBoundBehavior(UClass* Class, UObject& Owner, uint64 Context, uint64 Object,
	                                                  bool bBorrowed);
	/** @brief Wraps an object result using the current binding's lifetime.
	 * @param Class Concrete behavior subclass for the result.
	 * @param Context Host-issued context token for the result.
	 * @param Object Host-issued object token for the result.
	 * @return A borrowed wrapper for a callback-local target, a bound view
	 * for a long-lived target, or null when the result cannot be wrapped.
	 */
	MODENV_API UModBehavior* WrapBehaviorResult(UClass* Class, uint64 Context, uint64 Object);
	/** @brief Looks up a typed object using a game-authorized alias.
	 * @param Class Concrete behavior subclass for the projected type.
	 * @param Owner Mod or behavior requesting access from its World.
	 * @param Alias Alias published by the game.
	 * @param TypeId Requested public type of the object.
	 * @param bPlayerProvider Whether the alias must resolve a player provider.
	 * @return A World-scoped binding wrapper, or null when unavailable.
	 */
	static MODENV_API UModBehavior* FindBoundBehavior(UClass* Class, UObject* Owner, FName Alias, FName TypeId,
	                                                  bool bPlayerProvider);
	/** @brief Binds a delegate to a published Event on this behavior.
	 * @param Id Published Event identity.
	 * @param Signature Expected generated Event signature.
	 * @param SourceType Expected public type of the Event source.
	 * @param Delegate Callback stored in the World subscription.
	 * @param Token Receives the subscription token on success.
	 * @return Host status, or -1 when the loader bridge cannot dispatch.
	 */
	MODENV_API int32 BindBehaviorEvent(FName Id, const TCHAR* Signature, FName SourceType,
	                                   const FModBehaviorEvent& Delegate, FModExtensionToken& Token);
	/** @brief Authorization owner, this behavior itself for an unbound instance.
	 * @return Object result for behavior owner.
	 */
	MODENV_API UObject* GetBehaviorOwner() const;

	/// Registers generated Hook and Event overrides during World preparation.
	virtual void RegisterBehavior()
	{
	}

private:
	friend struct FModExtensionWorld;
	friend struct FModServiceView;
	friend class UModExtensionSubsystem;
	/// Releases the behavior for Mod loading and mounting.
	MODENV_API void ReleaseBehavior();
	/// Weak Unreal object reference for the binding owner in the mod behavior.
	TWeakObjectPtr<UObject> BindingOwner;
	/// Records the bound context selected for the mod behavior.
	uint64 BoundContext = 0;
	/// Records the bound object selected for the mod behavior.
	uint64 BoundObject = 0;
	/// Flag consulted when handling borrowed binding in the mod behavior.
	bool bBorrowedBinding = false;
	/// Flag consulted when handling released in the mod behavior.
	bool bReleased = false;
};
