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
	virtual void OnModRegister() override;
	virtual void OnModBind() override;
	virtual void OnModBeforeUnload() override;
};
