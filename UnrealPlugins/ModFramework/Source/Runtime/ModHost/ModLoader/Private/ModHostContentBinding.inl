// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostContentBinding.inl
 * @brief Defines the immutable content identity for one ModLoader image.
 * @details Only the variant-specific host compilation unit includes this
 * file. Without a generated contract it supplies no content identity.
 */
#include "CoreTypes.h"

#if defined(UMF_EXPECTED_CONTENT_DIGEST)
// Check the literal consumed at runtime as well as the symbol seen by
// the linker. Include the terminator to reject an embedded null or tail.
static_assert(
    []() constexpr
    {
	    constexpr TCHAR Expected[] = UMF_EXPECTED_CONTENT_DIGEST;
	    if (sizeof(Expected) != sizeof(ModContent::HostContentDigest))
	    {
		    return false;
	    }
	    constexpr SIZE_T Count = sizeof(Expected) / sizeof(TCHAR);
	    for (SIZE_T Index = 0; Index < Count; ++Index)
	    {
		    if (Expected[Index] != ModContent::HostContentDigest[Index])
		    {
			    return false;
		    }
	    }
	    return true;
    }(),
    "The generated host content digest differs from the build manifest.");

// Earlier portable headers supplied the digest without a symbol name.
// Only the compile-time match above makes that declaration sufficient.
#ifndef UMF_CONTENT_LINK_WITNESS
#define UMF_CONTENT_LINK_WITNESS UMF_EXPECTED_CONTENT_WITNESS
#endif
#endif

#if defined(UMF_CONTENT_LINK_WITNESS)
#if PLATFORM_WINDOWS
#define UMF_CONTENT_API __declspec(dllexport)
#elif PLATFORM_ANDROID || PLATFORM_LINUX
// ELF linkers may collect an unreferenced section even when the
// compiler emits the symbol. Retain the witness through the final link.
#define UMF_CONTENT_API \
	__attribute__((visibility("default"), used, retain, noinline))
#else
#define UMF_CONTENT_API \
	__attribute__((visibility("default"), used, noinline))
#endif
/** @brief Exposes the digest-specific symbol to the image inspector.
 * @return The immutable identity compiled from the generated header.
 */
extern "C" UMF_CONTENT_API const TCHAR* UMF_CONTENT_LINK_WITNESS()
{
	return ModContent::HostContentDigest;
}
#undef UMF_CONTENT_API
#endif

namespace Mod::Loader::Private
{
/** @brief Reads the contract identity linked into the loader.
 * @return The digest literal, or null for a host without a binding.
 */
const TCHAR* CompiledHostContentDigest()
{
#if defined(UMF_EXPECTED_CONTENT_WITNESS)
	// The symbol name comes from the manifest. A stale or mismatched
	// header cannot define the function called by this translation unit.
	return UMF_EXPECTED_CONTENT_WITNESS();
#else
	return nullptr;
#endif
}
} // namespace Mod::Loader::Private
