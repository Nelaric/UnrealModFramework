// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestPackageInstance.h
 * @brief Models a mounted test package and its instance lifecycle.
 * @details Part of the TestSuite Common module.
 */
#pragma once
#include "ModInstance.h"
#include "ModTestPackageInstance.generated.h"
/// Base mod instance for the cooked provider and consumer Blueprints.
UCLASS(Blueprintable)
class COMMON_API UModTestPackageInstance : public UModInstance
{
	GENERATED_BODY()
public:
	/// Records successful service and world API calls made by the consumer.
	void InvokeBoundServices();

private:
	/// Records the service context selected for the mod test package instance.
	uint64 ServiceContext = 0;
	/// Records the service object selected for the mod test package instance.
	uint64 ServiceObject = 0;

protected:
	/// Records registration and offers the score service for the provider package.
	virtual void ExecuteOnModRegister_Implementation() override;
	/// Records binding and acquires the score service for the consumer package.
	virtual void ExecuteOnModBind_Implementation() override;
	/// Records the unload notification while the package ID is still available.
	virtual void ExecuteOnModBeforeUnload_Implementation() override;
};
