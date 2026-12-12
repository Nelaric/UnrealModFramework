// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpUrl.cpp
 * @brief Keeps UE's platform HTTP backends and the provider's origin checks
 * on the same URL syntax.
 */
#include "ModHttpUrl.h"

#include "Misc/Char.h"

namespace Mod::Distribution::Http
{
namespace
{
bool IsEscapedUrl(const FString& Address)
{
	// Require escaped UTF-8. Some HTTP backends convert a TCHAR URL to ANSI before parsing the authority.
	for (int32 Index = 0; Index < Address.Len(); ++Index)
	{
		const TCHAR C = Address[Index];
		if (C <= TEXT(' ') || C >= 127 || C == TEXT('\\') || C == TEXT('#'))
		{
			return false;
		}
		if (C == TEXT('%') && (Address.Len() - Index < 3 || !FChar::IsHexDigit(Address[Index + 1]) ||
		                       !FChar::IsHexDigit(Address[Index + 2])))
		{
			return false;
		}
	}
	return true;
}

bool IsHost(const FString& Host)
{
	if (Host.StartsWith(TEXT("[")) && Host.EndsWith(TEXT("]")))
	{
		// Only bracketed IPv6 literals. Exclude zone IDs and escapes from the authority.
		const FString Literal = Host.Mid(1, Host.Len() - 2);
		for (const TCHAR C : Literal)
		{
			if (!FChar::IsHexDigit(C) && C != TEXT(':') && C != TEXT('.'))
			{
				return false;
			}
		}
		return Literal.Contains(TEXT(":"));
	}

	for (const TCHAR C : Host)
	{
		if (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('.'))
		{
			return false;
		}
	}
	return !Host.IsEmpty() && !Host.StartsWith(TEXT(".")) && !Host.Contains(TEXT(".."));
}

bool ParseAuthority(const FString& Authority, FString& Host, int32& Port)
{
	if (Authority.EndsWith(TEXT("]")) ||
	    !Authority.Split(TEXT(":"), &Host, nullptr, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
	{
		Host = Authority;
		return IsHost(Host);
	}

	const FString Number = Authority.Mid(Host.Len() + 1);
	if (Number.IsEmpty() || Number.Len() > 5)
	{
		return false;
	}
	Port = 0;
	for (const TCHAR Digit : Number)
	{
		if (Digit < TEXT('0') || Digit > TEXT('9'))
		{
			return false;
		}
		Port = Port * 10 + (Digit - TEXT('0'));
	}
	return Port > 0 && Port <= 65535 && IsHost(Host);
}
} // namespace

FEndpoint FEndpoint::Parse(const FString& Address)
{
	const bool bSecure = Address.StartsWith(TEXT("https://"));
	if ((!bSecure && !Address.StartsWith(TEXT("http://"))) || !IsEscapedUrl(Address))
	{
		return {};
	}

	const int32 Start = bSecure ? 8 : 7;
	int32 End = Start;
	while (End < Address.Len() && Address[End] != TEXT('/') && Address[End] != TEXT('?'))
	{
		++End;
	}
	FString Host;
	int32 Port = bSecure ? 443 : 80;
	if (!ParseAuthority(Address.Mid(Start, End - Start), Host, Port))
	{
		return {};
	}

	FString Origin = Address.Left(Start).ToLower() + Host.ToLower();
	if (Port != (bSecure ? 443 : 80))
	{
		Origin += FString::Printf(TEXT(":%d"), Port);
	}
	return {Address, MoveTemp(Origin)};
}

FEndpoint FEndpoint::Resolve(const FString& Reference) const
{
	if (Reference.IsEmpty() || Reference.StartsWith(TEXT("//")))
	{
		return {};
	}

	if (Reference.StartsWith(TEXT("https://")) || Reference.StartsWith(TEXT("http://")))
	{
		if (Origin.StartsWith(TEXT("https://")) && Reference.StartsWith(TEXT("http://")))
		{
			return {};
		}
		return Parse(Reference);
	}

	if (Url.IsEmpty() || Url.Contains(TEXT("?")))
	{
		return {};
	}
	if (Reference.StartsWith(TEXT("/")))
	{
		return Parse(Origin + Reference);
	}

	// Reject unsupported schemes instead of turning them into seemingly valid relative paths.
	for (const TCHAR C : Reference)
	{
		if (C == TEXT('/') || C == TEXT('?'))
		{
			break;
		}
		if (C == TEXT(':'))
		{
			return {};
		}
	}
	return Parse(Url + (Url.EndsWith(TEXT("/")) ? TEXT("") : TEXT("/")) + Reference);
}

bool FEndpoint::AcceptsResponse(const FString& EffectiveUrl) const
{
	return Url.Equals(EffectiveUrl, ESearchCase::CaseSensitive) || Origin == Parse(EffectiveUrl).Origin;
}

bool FEndpoint::CanAuthenticateWith(const FEndpoint& Trusted) const
{
	return Origin.StartsWith(TEXT("https://")) && Origin == Trusted.Origin;
}
} // namespace Mod::Distribution::Http
