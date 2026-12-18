// Copyright (c) 2026 Nelaric Contributors
/** @file ModSdkCallFrame.h
 * @brief Scope the reflected SDK entry points to an active executor call.
 */
#pragma once

#include "ModEnv.h"

namespace Mod::Env::Private
{
/** @brief Game Thread stack frame. A null receiver suspends access from an
 * outer reflected call.
 */
struct FSdkCallFrame
{
	/// Receiver identity held by the instance.
	UObject* Owner;
	/// Borrowed capability of this synchronous dispatch.
	IModCallContext& Context;
	/// Exact input and identity bound by the environment.
	const FCall& Incoming;
	/// Failure of an attempted continuation must reach the dispatcher.
	FString NextError;
};

/** @brief Points into the innermost frame only until the surrounding scope
 * guard unwinds.
 */
extern FSdkCallFrame* ActiveSdkCall;
/** @brief Borrowed context slot including any object bindings opened by a
 * synchronous service.
 */
extern const uint64* ActiveObjectContext;
} // namespace Mod::Env::Private
