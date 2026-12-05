// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstance.h */
#pragma once

#include "ModReflection.h"

/// Receives the native SDK lifecycle of an admitted Mod World.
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
	/// Receives successful registration for this native instance.
	virtual void OnModLoadCompleted()
	{
	}
	/// Receives readiness once after the World plan is published.
	virtual void OnModWorldReady()
	{
	}
	/// Releases user resources after World dispatch drains.
	virtual void OnModBeforeUnload()
	{
	}
};
