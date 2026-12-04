// Copyright (c) 2026 Nelaric Contributors
#include "ModSourceFailure.h"

#include <algorithm>

namespace Mod::ExportMetadata
{
namespace
{
thread_local FSourceFailureScope* ActiveFailureScope = nullptr;
}

FSourceFailureScope::FSourceFailureScope(std::span<const unsigned int> DeclaredCodes) noexcept
    : Previous(ActiveFailureScope), Codes(DeclaredCodes)
{
	ActiveFailureScope = this;
}

FSourceFailureScope::~FSourceFailureScope()
{
	ActiveFailureScope = Previous;
}

void FSourceFailureScope::Record(unsigned int Code) noexcept
{
	if (ActiveFailureScope && std::ranges::find(ActiveFailureScope->Codes, Code) != ActiveFailureScope->Codes.end())
	{
		ActiveFailureScope->Error = Code;
	}
}
} // namespace Mod::ExportMetadata
