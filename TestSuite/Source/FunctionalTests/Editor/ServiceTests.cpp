// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModLoader.h"
#include "ModTestRegistry.h"
#include "ModTestTypes.h"

namespace Mod::Tests
{
namespace
{
const FName ServiceId(TEXT("testsuite.score"));

struct FTestService
{
	FTestRegistry Fixture;
	TStrongObjectPtr<UModTestObject> Service;
	API::FRegistration Registration;

	bool Register(FAutomationTestBase& Test)
	{
		if (!Fixture.Open(Test))
		{
			return false;
		}
		Service.Reset(NewObject<UModTestObject>(GetTransientPackage()));
		return Take(Test, TEXT("Register service independently of the default provider"),
		            Fixture.Registry.RegisterService(ServiceId, Fixture.TypeId(), Fixture.Signature, Fixture.Scope,
		                                             Service.Get()),
		            Registration);
	}

	TModResult<API::FObjectBinding> Acquire()
	{
		return Fixture.Registry.BindService(ServiceId, Fixture.TypeId(), Fixture.Signature, Fixture.Caller);
	}
};

Loader::FMountedPackage ServiceConsumer(bool bRequired)
{
	Loader::FMountedPackage Package;
	Package.ModId = TEXT("a-consumer");
	Package.Extensions.SchemaVersion = 2;
	Package.Extensions.Services.Add({ServiceId,
	                                 TEXT("z-provider"),
	                                 FTestRegistry::TypeId(),
	                                 FTestRegistry::Signature,
	                                 {TEXT("2.0.0"), TEXT("3.0.0")},
	                                 bRequired});
	return Package;
}

Loader::FMountedPackage ServiceProvider()
{
	Loader::FMountedPackage Package;
	Package.ModId = TEXT("z-provider");
	Package.Extensions.SchemaVersion = 2;
	Loader::FServiceOffer Offer;
	Offer.Id = ServiceId;
	Offer.TypeId = FTestRegistry::TypeId();
	Offer.Signature = FTestRegistry::Signature;
	Offer.Version = TEXT("2.1.0");
	Package.Extensions.Provides.Add(MoveTemp(Offer));
	return Package;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceRegistrationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceRegistration",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceRegistrationTest::RunTest(const FString&)
{
	FTestService Service;
	if (!Service.Register(*this))
	{
		return false;
	}
	auto& Fixture = Service.Fixture;
	ExpectError(*this, TEXT("Service ID already has a provider in this scope"),
	            Fixture.Registry.RegisterService(ServiceId, Fixture.TypeId(), Fixture.Signature, Fixture.Scope,
	                                             Fixture.Object.Get()),
	            API::EError::InvalidArgument);
	return ExpectError(*this, TEXT("Original registration is still available"), Service.Acquire(), API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceAcquisitionTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceAcquisition",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceAcquisitionTest::RunTest(const FString&)
{
	FTestService Service;
	API::FObjectBinding Binding;
	UObject* Actual = nullptr;
	if (!Service.Register(*this) || !Take(*this, TEXT("Acquire the named service"), Service.Acquire(), Binding) ||
	    !Take(*this, TEXT("Resolve service target"), Service.Fixture.Enter(Binding), Actual))
	{
		return false;
	}
	return TestEqual(TEXT("Acquire the service instance and not the default provider"), Actual,
	                 static_cast<UObject*>(Service.Service.Get()));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceRevocationTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceRevocation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceRevocationTest::RunTest(const FString&)
{
	FTestService Service;
	API::FObjectBinding Binding;
	if (!Service.Register(*this) || !Take(*this, TEXT("Acquire a retained service view"), Service.Acquire(), Binding))
	{
		return false;
	}
	ExpectError(*this, TEXT("Retained view works before revocation"), Service.Fixture.Enter(Binding),
	            API::EError::None);
	Service.Registration.Reset();
	ExpectError(*this, TEXT("Retained view expires"), Service.Fixture.Enter(Binding), API::EError::BindingExpired);
	return ExpectError(*this, TEXT("Service cannot be acquired after revocation"), Service.Acquire(),
	                   API::EError::NotRegistered);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceSignatureTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceSignature",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceSignatureTest::RunTest(const FString&)
{
	FTestService Service;
	if (!Service.Register(*this))
	{
		return false;
	}
	auto& Fixture = Service.Fixture;
	ExpectError(*this, TEXT("Reject an incompatible service signature"),
	            Fixture.Registry.BindService(ServiceId, Fixture.TypeId(), TEXT("incompatible"), Fixture.Caller),
	            API::EError::SignatureMismatch);
	return ExpectError(*this, TEXT("Correct signature still works"), Service.Acquire(), API::EError::None);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceDependencyTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceDependency",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceDependencyTest::RunTest(const FString&)
{
	const auto Provider = ServiceProvider();
	const auto Consumer = ServiceConsumer(true);
	const Loader::FMountedPackage* Candidates[] = {&Consumer, &Provider};
	TArray<int32> Plan;
	FString Error;
	if (!TestTrue(TEXT("Admit exact matching service declaration"),
	              Loader::ResolvePackageOrder(Candidates, {}, Plan, Error)))
	{
		AddError(Error);
		return false;
	}
	return TestTrue(TEXT("Bind provider before consumer"), Plan == TArray<int32>({1, 0}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceVersionTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceVersion",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceVersionTest::RunTest(const FString&)
{
	auto Provider = ServiceProvider();
	const auto Consumer = ServiceConsumer(true);
	const Loader::FMountedPackage* Candidates[] = {&Consumer, &Provider};
	TArray<int32> Plan;
	FString Error;
	Provider.Extensions.Provides[0].Version = TEXT("3.0.0");
	TestFalse(TEXT("Reject the exclusive upper service version"),
	          Loader::ResolvePackageOrder(Candidates, {}, Plan, Error));
	TestTrue(TEXT("Version rejection identifies the service and its provider"),
	         Error.Contains(TEXT("testsuite.score from z-provider")));
	Provider.Extensions.Provides[0].Version = TEXT("2.0.0");
	return TestTrue(TEXT("Accept the inclusive lower service version"),
	                Loader::ResolvePackageOrder(Candidates, {}, Plan, Error));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceOptionalDependencyTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceOptionalDependency",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceOptionalDependencyTest::RunTest(const FString&)
{
	const auto Consumer = ServiceConsumer(false);
	const Loader::FMountedPackage* Candidates[] = {&Consumer};
	TArray<int32> Plan;
	FString Error;
	TestTrue(TEXT("Prepare consumer with no optional service provider"),
	         Loader::ResolvePackageOrder(Candidates, {}, Plan, Error));
	TestTrue(TEXT("No provider is synthesized"), Plan == TArray<int32>({0}));
	return TestTrue(TEXT("No error for an absent optional service"), Error.IsEmpty());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFunctionalServiceRequiredDependencyTest,
                                 "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.Service.ServiceRequiredDependency",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFunctionalServiceRequiredDependencyTest::RunTest(const FString&)
{
	const auto Consumer = ServiceConsumer(true);
	const Loader::FMountedPackage* Candidates[] = {&Consumer};
	TArray<int32> Plan;
	FString Error;
	TestFalse(TEXT("Required provider missing before activation"),
	          Loader::ResolvePackageOrder(Candidates, {}, Plan, Error));
	TestTrue(TEXT("No partial service plan"), Plan.IsEmpty());
	return TestEqual(TEXT("Qualified missing service diagnostic"), Error,
	                 FString(TEXT("a-consumer: missing or incompatible service testsuite.score from z-provider")));
}

} // namespace Mod::Tests

#endif
