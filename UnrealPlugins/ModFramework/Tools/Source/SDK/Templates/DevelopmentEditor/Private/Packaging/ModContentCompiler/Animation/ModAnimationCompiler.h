// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationCompiler.h
 * @brief Converts animation sequences into relocatable properties and
 * semantic track inputs.
 */
#pragma once

#include "ModPortableContent.h"

class UAnimSequence;
class UAnimBoneCompressionSettings;
class UAnimCurveCompressionSettings;
class UVariableFrameStrippingSettings;
struct FPerPlatformFrameRate;

/// Author-side animation compilation after namespace migration.
namespace Mod::Editor
{
/** @brief Maps a migrated sequence to its codec exports during capture.
 * @details The effective sampling rates remain installed through property
 * finalization and preload discovery.
 */
class FAnimationCodecScope
{
public:
	/** @brief Installs private codec settings on a concrete sequence.
	 * @param Object Export owned by the isolated migration package.
	 * @pre Run on the game thread. Keep the loaded object alive through
	 * capture.
	 * @post Unsupported settings leave the sequence unchanged. CompileAnimation
	 * will reject that sequence.
	 */
	explicit FAnimationCodecScope(UObject& Object);
	/** @brief Installs the exact sampling rates of a migrated sequence.
	 * @param Error Diagnostic including the asset path on failure.
	 * @return True when the timing is ready or this export has no sequence.
	 * @post The source settings are restored when the scope ends.
	 */
	bool PrepareTiming(FString& Error);
	/// Restores editor settings without altering the queued codec exports.
	~FAnimationCodecScope();
	/// The temporary settings have exactly one owner.
	FAnimationCodecScope(const FAnimationCodecScope&) = delete;
	/** @brief Prevents two scopes from restoring the same codec settings.
	 * @return Assignment is deleted and cannot yield a scope reference.
	 */
	FAnimationCodecScope& operator=(const FAnimationCodecScope&) = delete;

private:
	/// Borrowed sequence, null unless all settings have been installed.
	UAnimSequence* Sequence = nullptr;
	/// Original editor compression choices restored after dependency capture.
	UAnimBoneCompressionSettings* Bones = nullptr;
	/// Original editor curve compression settings.
	UAnimCurveCompressionSettings* Curves = nullptr;
	/// Original editor frame stripping policy.
	UVariableFrameStrippingSettings* Stripping = nullptr;
	/// Borrowed property on the migrated sequence while rates are replaced.
	FPerPlatformFrameRate* ActiveRates = nullptr;
	/// Original overrides, retained only when the effective rates differ.
	TUniquePtr<FPerPlatformFrameRate> OriginalRates;
};

/** @brief Captures sampled transforms, float curves and runtime properties.
 * @param Object Migrated sequence with loaded skeleton and data model.
 * @param Properties Relocatable archive filtering editor-only fields.
 * @param AddResource Appends one derived-data slot and its export fixup.
 * @param Error First unsupported or malformed sequence diagnostic.
 * @pre Call PrepareTiming and keep the scope alive on the game thread.
 * @return True once the property stream and resource slot are complete.
 * @failure Discard this export and the enclosing build.
 */
bool CompileAnimation(UObject& Object, FArchive& Properties,
                      TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error);
} // namespace Mod::Editor
