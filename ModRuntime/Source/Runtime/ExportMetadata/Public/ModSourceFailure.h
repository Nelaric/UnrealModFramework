// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceFailure.h */
#pragma once

#include <span>

namespace Mod::ExportMetadata
{
/// Records an explicit source error for the active native invocation.
EXPORTMETADATA_API void RecordSourceFailure(unsigned int Code) noexcept;

/// Captures the source errors declared by one generated native call.
class EXPORTMETADATA_API FSourceFailureScope
{
public:
	explicit FSourceFailureScope(std::span<const unsigned int> DeclaredCodes) noexcept;
	~FSourceFailureScope();

	FSourceFailureScope(const FSourceFailureScope&) = delete;
	FSourceFailureScope& operator=(const FSourceFailureScope&) = delete;

	unsigned int GetError() const noexcept
	{
		return Error;
	}

private:
	friend void RecordSourceFailure(unsigned int Code) noexcept;

	FSourceFailureScope* Previous;
	std::span<const unsigned int> Codes;
	unsigned int Error = 0;
};
} // namespace Mod::ExportMetadata
