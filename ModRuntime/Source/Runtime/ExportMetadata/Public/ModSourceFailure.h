// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceFailure.h */
#pragma once

#include <span>

namespace Mod::ExportMetadata
{
/// Captures the source errors declared by one generated native call.
class FSourceFailureScope
{
public:
	/** @brief Begins capturing errors for a generated native call.
	 * @param DeclaredCodes Published codes with storage that outlives this scope.
	 */
	EXPORTMETADATA_API explicit FSourceFailureScope(std::span<const unsigned int> DeclaredCodes) noexcept;

	/// Restores the previous failure capture on the calling thread.
	EXPORTMETADATA_API ~FSourceFailureScope();

	/// Disallows copying the active capture.
	FSourceFailureScope(const FSourceFailureScope&) = delete;
	/// Disallows replacing the active capture.
	FSourceFailureScope& operator=(const FSourceFailureScope&) = delete;

	/// Records an explicit source error for the active native invocation.
	EXPORTMETADATA_API static void Record(unsigned int Code) noexcept;

	/** @brief Reads the business status recorded for this invocation.
	 * @return The recorded error code, or zero if no declared error occurred.
	 */
	unsigned int GetError() const noexcept
	{
		return Error;
	}

private:
	FSourceFailureScope* Previous;
	std::span<const unsigned int> Codes;
	unsigned int Error = 0;
};
} // namespace Mod::ExportMetadata
