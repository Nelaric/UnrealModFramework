// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h
 * @brief Defines the native SDK view of an active Mod instance.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModReflection.h"

/** @brief Receives Game Thread lifecycle calls for an admitted Mod World.
 * @details Keep World-owned handles and callbacks scoped to the session.
 * Lifecycle methods run with a World binding for synchronous host calls.
 */
class UModInstance : public UObject
{
public:
	/** @brief Returns the public descriptor for native lifecycle instances.
	 * @return Reference to the static class.
	 */
	static const UClass& StaticClass()
	{
		static const UClass Type("UModInstance", &UObject::StaticClass());
		return Type;
	}
	/** @brief Returns the lifecycle descriptor of this object.
	 * @return Reference to the class.
	 */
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
