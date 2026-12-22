// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableContent.cpp
 * @brief Cross-platform content identities and paths shared by the author
 * and player.
 */
#include "ModPortableContent.h"

#include "Containers/StringConv.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#pragma push_macro("UI")
#undef UI
#define UI UMFOpenSSLUI
#include <openssl/sha.h>
#pragma pop_macro("UI")
THIRD_PARTY_INCLUDES_END

namespace ModContent
{
bool IsSafePath(const FString& RelativePath)
{
	if (RelativePath.IsEmpty() || RelativePath.Contains(TEXT("..")) || RelativePath.Len() > 512 ||
	    FTCHARToUTF8(*RelativePath).Length() > 512)
	{
		return false;
	}
	for (TCHAR Character : RelativePath)
	{
		if (Character < 32 || Character == 127 || FCString::Strchr(TEXT("\\:*?\"<>|"), Character))
		{
			return false;
		}
	}
	TArray<FString> Parts;
	RelativePath.ParseIntoArray(Parts, TEXT("/"), false);
	if (Parts.IsEmpty() || Parts.Num() > 32)
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || Part.Len() > 255 || Part.EndsWith(TEXT(".")) || FChar::IsWhitespace(Part[0]) ||
		    FChar::IsWhitespace(Part[Part.Len() - 1]))
		{
			return false;
		}
		// Windows reserves these device stems even when followed by a file extension.
		int32 Dot = INDEX_NONE;
		const FString Stem = (Part.FindChar(TEXT('.'), Dot) ? Part.Left(Dot) : Part).TrimEnd().ToUpper();
		if (Stem == TEXT("CON") || Stem == TEXT("NUL") || Stem == TEXT("PRN") || Stem == TEXT("AUX") ||
		    Stem == TEXT("CLOCK$") || Stem == TEXT("CONIN$") || Stem == TEXT("CONOUT$") ||
		    (Stem.Len() == 4 && (Stem.StartsWith(TEXT("COM")) || Stem.StartsWith(TEXT("LPT"))) &&
		     FCString::Strchr(TEXT("0123456789\u00b9\u00b2\u00b3"), Stem[3])))
		{
			return false;
		}
	}
	return !RelativePath.EndsWith(TEXT("/"));
}

FString Digest(TConstArrayView<uint8> Bytes)
{
	uint8 Hash[SHA256_DIGEST_LENGTH];
	return SHA256(Bytes.GetData(), Bytes.Num(), Hash) ? BytesToHex(Hash, UE_ARRAY_COUNT(Hash)).ToLower() : FString();
}
} // namespace ModContent
