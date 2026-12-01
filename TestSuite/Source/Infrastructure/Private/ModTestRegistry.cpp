// Copyright (c) 2026 Nelaric Contributors
#include "ModTestRegistry.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "ModTestTypes.h"

namespace Mod::Tests
{
FName FTestRegistry::TypeId()
{
	return FName(TEXT("ue.testsuite.registry-object"));
}

API::FTypeDescriptor FTestRegistry::Describe(FName Id)
{
	// These Registry tests treat the calling table as an opaque identity.
	static const uint8 TableIdentity = 0;
	API::FTypeDescriptor Descriptor;
	Descriptor.TypeId = Id;
	Descriptor.Class = UModTestObject::StaticClass();
	Descriptor.Signature = Signature;
	Descriptor.Calls = &TableIdentity;
	Descriptor.bAllowWorldless = true;
	return Descriptor;
}

bool FTestRegistry::Open(FAutomationTestBase& Test, TSet<FName> Permissions)
{
	Object.Reset(NewObject<UModTestObject>(GetTransientPackage()));
	return Take(Test, TEXT("Register type"), Registry.RegisterType(Describe()), Type) &&
	       Take(Test, TEXT("Open World scope"), Registry.OpenWorldScope(&World.Get()), Scope) &&
	       Take(Test, TEXT("Register provider"), Registry.RegisterProvider(TypeId(), Scope, Object.Get()), Provider) &&
	       Take(Test, TEXT("Create caller"), Registry.CreateCaller(Scope, MoveTemp(Permissions)), Caller) &&
	       Take(Test, TEXT("Bind provider"), Registry.BindProvider(TypeId(), Signature, Caller), Binding);
}

TModResult<UObject*> FTestRegistry::Enter(const API::FObjectBinding& Target, bool bMutable,
                                          TConstArrayView<FName> Permissions) const
{
	return API::FHostAccess::Enter(Target, TypeId(), API::EScope::World, Permissions, bMutable);
}
} // namespace Mod::Tests

#endif
