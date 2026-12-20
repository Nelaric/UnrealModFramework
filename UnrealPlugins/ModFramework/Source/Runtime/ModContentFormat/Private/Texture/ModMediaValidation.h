// Copyright (c) 2026 Nelaric Contributors
/** @file ModMediaValidation.h
 * @brief Checks the portable media texture and player descriptors.
 */
#pragma once

#include "Properties/ModPropertyValidator.h"

/// Validation of media assets that carry no encoded frames.
namespace ModContent::Texture
{
/// Tracks player identities for one portable content graph.
class FMediaValidation
{
public:
	/** @brief Restricts player references to the owning mod.
	 * @param PluginName Name from the validated graph.
	 */
	explicit FMediaValidation(const FString& PluginName) : Mount(TEXT("/") + PluginName + TEXT("/"))
	{
	}

	/** @brief Checks player settings and dynamic video surfaces.
	 * @param Package Package containing the export.
	 * @param Object Current export with validated native slots.
	 * @param Spans Tagged fields read from this export.
	 * @param Error Receives a diagnostic on failure.
	 * @pre Cross-package references have been resolved.
	 * @return True for valid media descriptors and unrelated types.
	 */
	bool Check(const FPortablePackage& Package, const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans,
	           FString& Error);

private:
	FString Mount;
	TSet<FGuid> Players;
};
} // namespace ModContent::Texture
