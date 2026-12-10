// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h */
#pragma once

#include "ModReflection.h"

/** @brief Receives Game Thread lifecycle calls for an admitted Mod World.
 * @details Keep World-owned handles and callbacks scoped to the session.
 * Lifecycle methods run with a World binding for synchronous host calls.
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
	/// Runs when the host enters the load-completed phase for this World.
	virtual void OnModLoadCompleted()
	{
	}
	/// Receives readiness once after the World plan is published.
	virtual void OnModWorldReady()
	{
	}
	/// Releases user resources during close after World dispatch drains.
	virtual void OnModBeforeUnload()
	{
	}
};
