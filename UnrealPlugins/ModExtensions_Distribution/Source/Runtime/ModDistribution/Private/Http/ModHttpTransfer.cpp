// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpTransfer.cpp
 * @brief Streams HTTP payloads without allowing an error body or a
 * mismatched range into a package.
 */
#include "ModHttpTransfer.h"

#include "HAL/PlatformFileManager.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

namespace Mod::Distribution::Http
{
namespace
{
constexpr int64 MaxReplyBytes = 16 * 1024 * 1024;
constexpr int32 MaxOverlapBytes = 16 * 1024;

bool ParseByteCount(const FString& Text, int64& Out)
{
	if (Text.IsEmpty())
	{
		return false;
	}
	int64 Number = 0;
	for (const TCHAR C : Text)
	{
		const int32 Digit = C - TEXT('0');
		if (Digit < 0 || Digit > 9 || Number > (MAX_int64 - Digit) / 10)
		{
			return false;
		}
		Number = Number * 10 + Digit;
	}
	Out = Number;
	return true;
}

// Only a single open-ended bytes=N- request is issued. A shorter advertised interval is not a complete file.
bool ParseRange(const FString& Header, int64 Start, int64& Total)
{
	FString Interval;
	FString Size;
	FString First;
	FString Last;
	int64 Begin = 0;
	int64 End = 0;
	return Header.StartsWith(TEXT("bytes ")) && Header.Mid(6).Split(TEXT("/"), &Interval, &Size) &&
	       Interval.Split(TEXT("-"), &First, &Last) && ParseByteCount(First, Begin) && Begin == Start &&
	       ParseByteCount(Last, End) && ParseByteCount(Size, Total) && Total > Start && End == Total - 1;
}

FString GetRangeValidator(const TMap<FString, FString>& Headers)
{
	// Do not echo arbitrary header text. If-Range requires a strong entity tag or an HTTP date.
	const FString Tag = Headers.FindRef(TEXT("etag"));
	if (Tag.Len() >= 2 && Tag.Len() <= 1024 && Tag[0] == TEXT('"') && Tag[Tag.Len() - 1] == TEXT('"'))
	{
		for (int32 Index = 1; Index < Tag.Len() - 1; ++Index)
		{
			if (Tag[Index] <= TEXT(' ') || Tag[Index] >= 127 || Tag[Index] == TEXT('"'))
			{
				return {};
			}
		}
		return Tag;
	}
	FDateTime Modified;
	return FDateTime::ParseHttpDate(Headers.FindRef(TEXT("last-modified")), Modified) ? Modified.ToHttpDate()
	                                                                                  : FString();
}

int32 RetryDelay(const FString& Header)
{
	int64 Seconds = 0;
	if (!ParseByteCount(Header, Seconds))
	{
		FDateTime Date;
		if (!FDateTime::ParseHttpDate(Header, Date))
		{
			return 0;
		}
		Seconds = static_cast<int64>((Date - FDateTime::UtcNow()).GetTotalSeconds());
	}
	return static_cast<int32>(FMath::Clamp<int64>(Seconds, 0, MAX_int32));
}
} // namespace

bool FTransfer::Attach(const FHttpRequestRef& Request, FEndpoint Endpoint, FDownloadTarget Destination)
{
	Target = MoveTemp(Endpoint);
	Download = MoveTemp(Destination);
	if (!Download.Path.IsEmpty())
	{
		Total.store(Download.Size);
		Request->SetHeader(TEXT("Accept-Encoding"), TEXT("identity"));
		PrepareRange(*Request);
	}

	// UE can queue game-thread header callbacks until after it has delivered body bytes. HTTP-thread
	// dispatch makes the final status and headers available before streaming on curl and Apple backends.
	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
	const TSharedRef<FTransfer> Self = AsShared();
	Request->OnStatusCodeReceived().BindLambda(
	    [Self](FHttpRequestPtr, int32 Status)
	    {
		    FScopeLock Lock(&Self->Mutex);
		    if (!Self->bClosed)
		    {
			    Self->Reply.Status = Status;
			    Self->Headers.Reset();
		    }
	    });
	Request->OnHeaderReceived().BindLambda([Self](FHttpRequestPtr, const FString& Key, const FString& Value)
	                                       { Self->ReceiveHeader(Key, Value); });
	Request->OnRequestProgress64().BindLambda(
	    [Self](FHttpRequestPtr, uint64 Uploaded, uint64)
	    { Self->Sent.store(static_cast<int64>(FMath::Min<uint64>(Uploaded, MAX_int64))); });
	Request->OnProcessRequestComplete().BindLambda(
	    [Self](FHttpRequestPtr Completed, FHttpResponsePtr Response, bool bConnected)
	    { Self->Finish(Completed->GetEffectiveURL(), Response, bConnected); });

	const TWeakPtr<IHttpRequest, ESPMode::ThreadSafe> WeakRequest = Request;
	return Request->SetResponseBodyReceiveStreamDelegateV2(FHttpRequestStreamDelegateV2::CreateLambda(
	    [Self, WeakRequest](void* Buffer, int64& Length)
	    {
		    const FHttpRequestPtr Source = WeakRequest.Pin();
		    if (!Source || !Self->Receive(Source->GetEffectiveURL(), static_cast<const uint8*>(Buffer), Length))
		    {
			    Length = 0;
		    }
	    }));
}

void FTransfer::PrepareRange(IHttpRequest& Request)
{
	if (Download.bRestart)
	{
		return;
	}

	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const int64 Offset = Files.FileSize(*Download.Path);
	if (Offset <= 0 || (Download.Size > 0 && Offset >= Download.Size))
	{
		return;
	}

	if (!Download.Validator.IsEmpty())
	{
		Request.SetHeader(TEXT("If-Range"), Download.Validator);
		Reply.Validator = Download.Validator;
	}
	else
	{
		// No sidecar is permitted. The caller reserves this path for one release. Compare the join
		// across invocations to catch stale prefixes even when the origin supplies no validator.
		TUniquePtr<IFileHandle> Previous(Files.OpenRead(*Download.Path));
		Overlap.SetNumUninitialized(static_cast<int32>(FMath::Min<int64>(Offset, MaxOverlapBytes)));
		if (!Previous || !Previous->Seek(Offset - Overlap.Num()) || !Previous->Read(Overlap.GetData(), Overlap.Num()))
		{
			Overlap.Reset();
			return;
		}
	}

	RangeStart = Offset - Overlap.Num();
	Received.store(Offset);
	Request.SetHeader(TEXT("Range"), FString::Printf(TEXT("bytes=%lld-"), static_cast<long long>(RangeStart)));
}

void FTransfer::ReceiveHeader(const FString& Key, const FString& Value)
{
	const FString Name = Key.ToLower();
	if (Name != TEXT("content-length") && Name != TEXT("content-range") && Name != TEXT("content-encoding") &&
	    Name != TEXT("etag") && Name != TEXT("last-modified") && Name != TEXT("retry-after"))
	{
		return;
	}
	FScopeLock Lock(&Mutex);
	if (bClosed || File)
	{
		return;
	}

	if (Headers.Contains(Name))
	{
		// Duplicate framing fields are ambiguous. Keep them invalid even when a later value is well formed.
		Headers[Name] = TEXT("invalid duplicate");
		return;
	}
	Headers.Add(Name, Value.TrimStartAndEnd());
	if (Download.Path.IsEmpty() && Name == TEXT("content-length"))
	{
		int64 Size = 0;
		if (ParseByteCount(Value, Size))
		{
			Total.store(Size);
		}
	}
}

bool FTransfer::Receive(const FString& EffectiveUrl, const uint8* Bytes, int64 Length)
{
	FScopeLock Lock(&Mutex);
	if (bClosed || Reply.Error != EReceiveError::None || Length < 0)
	{
		return false;
	}
	if (Length == 0)
	{
		return true;
	}

	if (!File && Reply.Body.IsEmpty() && !Target.AcceptsResponse(EffectiveUrl))
	{
		Reply.Error = EReceiveError::Redirect;
		return false;
	}
	// Discard error pages without buffering them or obscuring a 401, 416 or 503 with a metadata limit.
	if (Reply.Status >= 300)
	{
		return true;
	}
	if (!Download.Path.IsEmpty())
	{
		if (Reply.Status != 200 && Reply.Status != 206)
		{
			return true;
		}
		return (File || BeginFile()) && WriteFile(Bytes, Length);
	}

	if (Length > MaxReplyBytes - Reply.Body.Num())
	{
		Reply.Error = EReceiveError::TooLarge;
		return false;
	}
	Reply.Body.Append(Bytes, static_cast<int32>(Length));
	Received.store(Reply.Body.Num());
	return true;
}

bool FTransfer::BeginFile()
{
	const FString Encoding = Headers.FindRef(TEXT("content-encoding"));
	int64 Length = 0;
	const FString* Declared = Headers.Find(TEXT("content-length"));
	if ((!Encoding.IsEmpty() && !Encoding.Equals(TEXT("identity"), ESearchCase::IgnoreCase)) ||
	    (Declared && (!ParseByteCount(*Declared, Length) || Length == 0)))
	{
		Reply.Error = EReceiveError::InvalidPayload;
		return false;
	}

	const bool bAppend = Reply.Status == 206;
	const FString Validator = GetRangeValidator(Headers);
	int64 WholeSize = Length;
	if (bAppend)
	{
		const bool bChanged = !Download.Validator.IsEmpty() && !Validator.IsEmpty() &&
		                      !Download.Validator.Equals(Validator, ESearchCase::CaseSensitive);
		if (Received.load() <= 0 || bChanged ||
		    !ParseRange(Headers.FindRef(TEXT("content-range")), RangeStart, WholeSize) ||
		    WholeSize <= Received.load() || (Declared && Length != WholeSize - RangeStart) ||
		    (Download.Size > 0 && WholeSize != Download.Size))
		{
			Reply.Error = EReceiveError::InvalidRange;
			return false;
		}
	}
	else
	{
		// A 200 in response to Range means the server ignored the range or If-Range no longer matches.
		// A valid full response replaces the prefix and must never be appended to it.
		if (Headers.Contains(TEXT("content-range")) || (Declared && Download.Size > 0 && Length != Download.Size))
		{
			Reply.Error = EReceiveError::InvalidPayload;
			return false;
		}
		Overlap.Reset();
		Received.store(0);
	}

	Total.store(WholeSize > 0 ? WholeSize : Download.Size);
	Reply.Validator = Validator;
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	File.Reset(Files.OpenWrite(*Download.Path, bAppend));
	// Check again after opening. Another writer could have replaced the prefix during the network round trip.
	if (!File || File->Tell() != Received.load())
	{
		Reply.Error = EReceiveError::FileWrite;
		return false;
	}
	return true;
}

bool FTransfer::WriteFile(const uint8* Bytes, int64 Length)
{
	if (Compared < Overlap.Num())
	{
		const int32 Count = static_cast<int32>(FMath::Min<int64>(Length, Overlap.Num() - Compared));
		if (FMemory::Memcmp(Bytes, Overlap.GetData() + Compared, Count) != 0)
		{
			Reply.Error = EReceiveError::InvalidRange;
			return false;
		}
		Compared += Count;
		Bytes += Count;
		Length -= Count;
	}

	const int64 Offset = Received.load();
	const int64 Expected = Total.load();
	if (Length > MAX_int64 - Offset || (Expected > 0 && Length > Expected - Offset))
	{
		Reply.Error = EReceiveError::InvalidPayload;
		return false;
	}
	if (Length > 0 && !File->Write(Bytes, Length))
	{
		Reply.Error = EReceiveError::FileWrite;
		return false;
	}
	Received.store(Offset + Length);
	return true;
}

void FTransfer::Finish(const FString& EffectiveUrl, const FHttpResponsePtr& Response, bool bConnected)
{
	FScopeLock Lock(&Mutex);
	if (bClosed)
	{
		return;
	}
	bClosed = true;

	if (Response)
	{
		Reply.Status = Response->GetResponseCode();
	}
	Reply.bConnected = bConnected && Response.IsValid();
	if (Reply.Status > 0 && !Target.AcceptsResponse(EffectiveUrl))
	{
		Reply.Error = EReceiveError::Redirect;
	}
	Reply.RetryAfter = RetryDelay(Headers.FindRef(TEXT("retry-after")));

	if (File)
	{
		if (!File->Flush() || File->Tell() != Received.load())
		{
			Reply.Error = EReceiveError::FileWrite;
		}
		File.Reset();
	}
	else if (!Download.Path.IsEmpty() && Reply.bConnected && (Reply.Status == 200 || Reply.Status == 206) &&
	         Reply.Error == EReceiveError::None)
	{
		Reply.Error = EReceiveError::InvalidPayload;
	}

	// Even a platform-reported success is incomplete when the final byte count disagrees with the range.
	if (!Download.Path.IsEmpty() && Total.load() > 0 && Received.load() != Total.load() &&
	    (Reply.Status == 200 || Reply.Status == 206))
	{
		Reply.bConnected = false;
	}
	bReady.store(true);
}

void FTransfer::Stop()
{
	FScopeLock Lock(&Mutex);
	bClosed = true;
	File.Reset();
}

bool FTransfer::TakeReply(FReply& Out)
{
	if (!bReady.load())
	{
		return false;
	}
	Out = MoveTemp(Reply);
	return true;
}
} // namespace Mod::Distribution::Http
