// Copyright (c) 2026 Nelaric Contributors
#pragma once

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModAPIHost.h"
#include "ModAPINative.h"
#include "ModTestWorld.h"

namespace Mod::Tests
{
template <class T> bool Take(FAutomationTestBase& Test, const TCHAR* What, TModResult<T> Result, T& Out)
{
	if (!Test.TestEqual(What, static_cast<uint8>(Result.GetError()), static_cast<uint8>(API::EError::None)))
	{
		return false;
	}
	Out = MoveTemp(Result.GetValue());
	return true;
}

template <class T>
bool ExpectError(FAutomationTestBase& Test, const TCHAR* What, const TModResult<T>& Result, API::EError Expected)
{
	return Test.TestEqual(What, static_cast<uint8>(Result.GetError()), static_cast<uint8>(Expected));
}

class INFRASTRUCTURE_API FTestRegistry
{
public:
	static FName TypeId();
	static constexpr const TCHAR* Signature = TEXT("TestRegistry.Type.v1");
	static API::FTypeDescriptor Describe(FName Id = TypeId());

	bool Open(FAutomationTestBase& Test, TSet<FName> Permissions = {});
	TModResult<UObject*> Enter(const API::FObjectBinding& Target, bool bMutable = false,
	                           TConstArrayView<FName> Permissions = {}) const;

	FTestWorld World;
	API::FRegistry Registry;
	TStrongObjectPtr<UObject> Object;
	API::FRegistration Type;
	API::FRegistration Provider;
	API::FScope Scope;
	API::FCaller Caller;
	API::FObjectBinding Binding;
};
} // namespace Mod::Tests

#endif
