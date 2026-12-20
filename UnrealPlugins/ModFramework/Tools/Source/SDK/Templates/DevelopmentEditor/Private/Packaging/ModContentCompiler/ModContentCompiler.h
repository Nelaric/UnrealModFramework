// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentCompiler.h
 * @brief Builds portable source and object sections after GUID migration.
 */
#pragma once

#include "Animation/ModAnimationLoad.h"
#include "ModPortableContent.h"

class FJsonObject;

/// Authoring operations that run in the SDK editor's package commandlet.
namespace Mod::Editor
{
struct FProjectModStage;

/** @brief Shares one isolated source mount between Blueprint binding and
 * package compilation.
 */
class FPortableSourceMount
{
public:
	/// Unregisters the mount on success or failure.
	~FPortableSourceMount();

	/** @brief Mounts the saved migration and initializes its sequences.
	 * @param Stage Captured source directory and package mapping.
	 * @param Error First mount or animation failure.
	 * @return True when the source snapshot is ready for binding.
	 */
	bool Open(const FProjectModStage& Stage, FString& Error);

private:
	/// Registered Mod package prefix.
	FString Root;
	/// Physical path corresponding to the registered prefix.
	FString Directory;
	/// Keeps prepared sequences available through package capture.
	FAnimationSourceLoad Animations;
};

/** @brief Validates the SDK contract and compiles all staged packages.
 * @param Stage Migrated plugin with its saved package mapping.
 * @param SDK Directory of the owning authoring plugin.
 * @param Settings Author settings embedded by the SDK generator.
 * @param Deadline Absolute FPlatformTime deadline.
 * @param Out Receives the bound L0 sources and L1 objects only on success.
 * @param Error First failure during collection or compilation.
 * @pre Call on the game thread with the migrated snapshot mounted.
 * @return False on timeout, incompatible protocol or any invalid asset.
 */
bool CompilePortableContent(const FProjectModStage& Stage, const FString& SDK, const FJsonObject& Settings,
                            double Deadline, ModContent::FPortablePayload& Out, FString& Error);
} // namespace Mod::Editor
