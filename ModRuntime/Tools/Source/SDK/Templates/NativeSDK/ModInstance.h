// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h */
#pragma once

#include "ModReflection.h"

/** @brief Receives Game Thread lifecycle calls for an admitted Mod.
 * @details State is owned by the GameInstance. Each World-ready callback
 * supplies a binding for that World and its live objects.
 */
class UModInstance : public UObject
{
public:
	/// Returns the public descriptor for native lifecycle instances.
	static const UClass& StaticClass()
	{
		static const UClass Type("UModInstance", &UObject::StaticClass());
		return Type;
	}
	/// Returns the lifecycle descriptor of this object.
	const UClass& GetClass() const override
	{
		return StaticClass();
	}

public:
	/// Runs once when the Mod has loaded into the GameInstance.
	virtual void OnModLoadCompleted()
	{
	}
	/// Runs after each World plan has been published.
	virtual void OnModWorldReady()
	{
	}
	/// Releases state specific to a World after its callbacks have drained.
	virtual void OnModWorldClosing()
	{
	}
	/// Releases GameInstance-owned resources after child Worlds have drained.
	virtual void OnModBeforeUnload()
	{
	}
};
