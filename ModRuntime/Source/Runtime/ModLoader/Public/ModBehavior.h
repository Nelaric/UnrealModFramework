// Copyright (c) 2026 Nelaric Contributors
/** @file ModBehavior.h */
#pragma once

#include "ModExtensionLibrary.h"
#include "UObject/Object.h"

#include "ModBehavior.generated.h"

/// A Mod-owned behavior instance attached to its authorized World.
UCLASS(Abstract, BlueprintType, Blueprintable, MinimalAPI, meta = (DontUseGenericSpawnObject))
class UModBehavior : public UObject
{
	GENERATED_BODY()

public:
	/// Unsubscribes a delegate installed on this behavior.
	UFUNCTION(BlueprintCallable, Category = "Mod|Event")
	MODLOADER_API void UnbindEvent(const FModExtensionToken& Token);

public:
	/// Returns the World that owns the behavior instance.
	MODLOADER_API UWorld* GetWorld() const override;

protected:
	/// Resolves the checked call target of an exported API.
	MODLOADER_API bool ResolveBehaviorTarget(FName TypeId, const TCHAR* Signature, uint64& Context, uint64& Object);
	/// Resolves an object argument within the calling Mod and World.
	static MODLOADER_API bool ResolveBehaviorArgument(UObject& Owner, UModBehavior& Argument, FName TypeId,
	                                                  const TCHAR* Signature, uint64& Context, uint64& Object);
	/// Creates a typed reference from a host-issued binding.
	static MODLOADER_API UModBehavior* MakeBoundBehavior(UClass* Class, UObject& Owner, uint64 Context, uint64 Object,
	                                                     bool bBorrowed);
	/// Wraps an object result with the lifetime of the current call target.
	MODLOADER_API UModBehavior* WrapBehaviorResult(UClass* Class, uint64 Context, uint64 Object);
	/// Finds a typed reference using an alias authorized by the game.
	static MODLOADER_API UModBehavior* FindBoundBehavior(UClass* Class, UObject* Owner, FName Alias, FName TypeId,
	                                                     bool bPlayerProvider);
	/// Binds a delegate to a published Event on this behavior.
	MODLOADER_API int32 BindBehaviorEvent(FName Id, const TCHAR* Signature, FName SourceType,
	                                      const FModBehaviorEvent& Delegate, FModExtensionToken& Token);
	/// Returns the host-created Mod owner for this behavior.
	MODLOADER_API UObject* GetBehaviorOwner() const;

	/// Registers generated Hook and Event overrides during World preparation.
	virtual void RegisterBehavior()
	{
	}

private:
	friend struct FModExtensionWorld;
	friend class UModExtensionSubsystem;
	MODLOADER_API void ReleaseBehavior();
	TWeakObjectPtr<UObject> BindingOwner;
	uint64 BoundContext = 0;
	uint64 BoundObject = 0;
	bool bBorrowedBinding = false;
	bool bReleased = false;
};
