// Copyright (c) 2026 Nelaric Contributors
/** @file ModTestRegistry.h
 * @brief Declares the case registry used by native test modules.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModAPIHost.h"
#include "ModAPINative.h"
#include "ModTestWorld.h"

namespace Mod::Tests
{
/// Moves a successful result to the output and reports errors to the test.
template <class T> bool Take(FAutomationTestBase& Test, const TCHAR* What, TModResult<T> Result, T& Out)
{
	if (!Test.TestEqual(What, static_cast<uint8>(Result.GetError()), static_cast<uint8>(API::EError::None)))
	{
		return false;
	}
	Out = MoveTemp(Result.GetValue());
	return true;
}

/// Asserts that the result carries the expected API error.
template <class T>
bool ExpectError(FAutomationTestBase& Test, const TCHAR* What, const TModResult<T>& Result, API::EError Expected)
{
	return Test.TestEqual(What, static_cast<uint8>(Result.GetError()), static_cast<uint8>(Expected));
}

/// Owns the Registry, World, and handles for a bound test provider.
class INFRASTRUCTURE_API FTestRegistry
{
public:
	/// Returns the type ID shared by the test provider and its binding.
	static FName TypeId();

	/// Signature used by the test type descriptor and provider binding.
	static constexpr const TCHAR* Signature = TEXT("TestRegistry.Type.v1");

	/// Builds the test type descriptor for the supplied type ID.
	static API::FTypeDescriptor Describe(FName Id = TypeId());

	/** @brief Registers and binds the test provider in the fixture's World.
	 * @param Test Receives a test assertion for each setup step attempted.
	 * @param Permissions Permissions granted to the test caller.
	 * @return Whether all setup steps completed successfully.
	 */
	bool Open(FAutomationTestBase& Test, TSet<FName> Permissions = {});

	/** @brief Resolves a World-scoped binding for the fixture's test type.
	 * @param Target Binding to resolve.
	 * @param bMutable Whether to require write access.
	 * @param Permissions Permissions the caller must hold for this access.
	 * @return The bound object or the Registry access error.
	 */
	TModResult<UObject*> Enter(const API::FObjectBinding& Target, bool bMutable = false,
	                           TConstArrayView<FName> Permissions = {}) const;

	/// World used when opening the Registry scope.
	FTestWorld World;

	/// Registry that owns the test type, provider, and caller records.
	API::FRegistry Registry;

	/// Strong reference to the UObject registered as the provider.
	TStrongObjectPtr<UObject> Object;

	/// Registration for the fixture's object type.
	API::FRegistration Type;

	/// Registration for the provider in the World scope.
	API::FRegistration Provider;

	/// Registry scope opened for the fixture's World.
	API::FScope Scope;

	/// Caller issued in the World scope with the supplied permissions.
	API::FCaller Caller;

	/// Provider binding issued to the test caller during setup.
	API::FObjectBinding Binding;
};
} // namespace Mod::Tests

#endif
