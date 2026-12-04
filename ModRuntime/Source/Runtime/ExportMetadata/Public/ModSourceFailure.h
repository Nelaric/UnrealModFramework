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
	EXPORTMETADATA_API explicit FSourceFailureScope(std::span<const unsigned int> DeclaredCodes) noexcept;
	EXPORTMETADATA_API ~FSourceFailureScope();

	FSourceFailureScope(const FSourceFailureScope&) = delete;
	FSourceFailureScope& operator=(const FSourceFailureScope&) = delete;

	/// Records an explicit source error for the active native invocation.
	EXPORTMETADATA_API static void Record(unsigned int Code) noexcept;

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
