// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h
 * @brief Defines the native SDK view of an active Mod instance.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "ModReflection.h"
#include "ModAsset.h"

/** @brief Receives Game Thread lifecycle calls for an admitted Mod.
 * @details State is owned by the GameInstance. Each World-ready callback
 * supplies a binding for that World and its live objects.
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
	/// Runs once when the Mod has loaded into the GameInstance.
	virtual void OnModLoadCompleted()
	{
	}
	/// Requests World registrations during the host's registration phase.
	virtual void OnModRegister()
	{
	}
	/// Acquires already published services during the binding phase.
	virtual void OnModBind()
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
