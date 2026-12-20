// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationStreams.cpp
 * @brief Checks all sampling rates before exposing a target stream.
 * @details Each rate shares the source skeleton and curve identities.
 * Absolute animations also share the original rich curve keys.
 */
#include "Animation/ModAnimationStreams.h"

#include "Containers/StringConv.h"

namespace ModContent::AnimWire
{
namespace RateStreams
{
// These are the UE 5.6 wire values of RCIM_Cubic, RCTWM_WeightedBoth and
// RCCE_None. The format reader does not depend on the Engine module.
constexpr uint8 LastInterpolation = 2;
constexpr uint8 LastWeightMode = 3;
constexpr uint8 LastExtrapolation = 5;
constexpr int64 CurveKeyBytes = 26;

bool ReadChannel(FArchive& Reader, int64 End, int32 Count, bool bRotation)
{
	const int64 Width = bRotation ? 16 : 12;
	if (Count * Width > End - Reader.Tell())
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		float X = 0, Y = 0, Z = 0;
		Reader << X << Y << Z;
		if (Reader.IsError() || !FMath::IsFinite(X) || !FMath::IsFinite(Y) || !FMath::IsFinite(Z))
		{
			return false;
		}
		if (bRotation)
		{
			float W = 0;
			Reader << W;
			if (Reader.IsError() || !FMath::IsFinite(W) || !FQuat4f(X, Y, Z, W).IsNormalized())
			{
				return false;
			}
		}
	}
	return true;
}

bool ReadTracks(FArchive& Reader, int64 End, const FSequenceHeader& Header, int32 Target, TArray<int32>& Bones)
{
	const int32 Keys = Header.KeysForTarget(Target);
	int32 Previous = INDEX_NONE;
	for (int32 Track = 0; Track < Header.Tracks; ++Track)
	{
		if (End - Reader.Tell() < 5)
		{
			return false;
		}
		int32 Bone = INDEX_NONE;
		uint8 Mask = 0;
		Reader << Bone << Mask;
		if (Reader.IsError() || Mask > DenseChannels || Bone <= Previous || Bone >= Header.Bones ||
		    (Track == 0 && (Bone == 0) != ((Header.Flags & RootTrack) != 0)))
		{
			return false;
		}
		if (Target == 0)
		{
			Bones.Add(Bone);
		}
		else if (Bone != Bones[Track])
		{
			return false;
		}
		Previous = Bone;

		// Each bit selects full-rate samples instead of a single value.
		if (!ReadChannel(Reader, End, (Mask & DenseTranslation) ? Keys : 1, false) ||
		    !ReadChannel(Reader, End, (Mask & DenseRotation) ? Keys : 1, true) ||
		    !ReadChannel(Reader, End, (Mask & DenseScale) ? Keys : 1, false))
		{
			return false;
		}
	}
	return true;
}

bool ReadCurveName(FArchive& Reader, int64 End, FString& Identity)
{
	if (End - Reader.Tell() < 4)
	{
		return false;
	}
	int32 Length = 0;
	Reader << Length;
	ANSICHAR Bytes[4096];
	if (Reader.IsError() || Length <= 0 || Length > static_cast<int32>(UE_ARRAY_COUNT(Bytes)) ||
	    Length + 4 > End - Reader.Tell())
	{
		return false;
	}
	Reader.Serialize(Bytes, Length);
	int32 Number = 0;
	Reader << Number;
	if (Reader.IsError() || Number < 0)
	{
		return false;
	}
	const FUTF8ToTCHAR Decoded(Bytes, Length);
	if (Decoded.Length() <= 0 || Decoded.Length() >= NAME_SIZE)
	{
		return false;
	}
	const FTCHARToUTF8 Encoded(Decoded.Get(), Decoded.Length());
	if (Encoded.Length() != Length || FMemory::Memcmp(Encoded.Get(), Bytes, Length) != 0)
	{
		return false;
	}
	for (int32 I = 0; I < Decoded.Length(); ++I)
	{
		const TCHAR Ch = Decoded.Get()[I];
		if (Ch < 32 || Ch == 127)
		{
			return false;
		}
	}
	Identity = FString(Decoded.Length(), Decoded.Get());
	if (!Number && Identity.Equals(TEXT("None"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	// Keep the number separate from digits already present in the plain name.
	Identity.AppendChar(TEXT('\n'));
	Identity.AppendInt(Number);
	return true;
}

bool ReadCurveKeys(FArchive& Reader, int64 End)
{
	if (End - Reader.Tell() < 10)
	{
		return false;
	}
	float DefaultValue = 0;
	uint8 Pre = 0, Post = 0;
	int32 Count = 0;
	Reader << DefaultValue << Pre << Post << Count;
	if (Reader.IsError() || !FMath::IsFinite(DefaultValue) || Pre > LastExtrapolation || Post > LastExtrapolation ||
	    Count < 0 || Count > MaxSamples || Count * CurveKeyBytes > End - Reader.Tell())
	{
		return false;
	}
	float Previous = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FCurveSample Sample;
		if (!Sample.Serialize(Reader) || Sample.Interpolation > LastInterpolation ||
		    Sample.WeightMode > LastWeightMode || (Index > 0 && Sample.Time <= Previous))
		{
			return false;
		}
		Previous = Sample.Time;
	}
	return true;
}

bool ReadCurves(FArchive& Reader, int64 End, int32 Count, TArray<FString>& Reference)
{
	TArray<FString> Names;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!ReadCurveName(Reader, End, Names.AddDefaulted_GetRef()) || !ReadCurveKeys(Reader, End))
		{
			return false;
		}
	}
	if (Reader.Tell() != End || Reader.IsError())
	{
		return false;
	}

	// Compare name sets without interning names or requiring the editor to
	// enumerate additive curves in the same order at different rates.
	Names.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });
	if (!Reference.IsEmpty())
	{
		return Names == Reference;
	}
	for (int32 Index = 1; Index < Names.Num(); ++Index)
	{
		if (Names[Index - 1].Equals(Names[Index], ESearchCase::IgnoreCase))
		{
			return false;
		}
	}
	Reference = MoveTemp(Names);
	return true;
}
} // namespace RateStreams

bool ReadRateStreams(FArchive& Reader, const FSequenceHeader& Header, FRateStream (&Out)[TargetCount])
{
	const int64 Size = Reader.TotalSize();
	if (!Reader.IsLoading() || Reader.IsError() || Size > MaxBytes || Reader.Tell() < 0 || Reader.Tell() > Size)
	{
		return false;
	}

	FRateStream Streams[TargetCount];
	TArray<int32> Bones;
	TArray<FString> Curves;
	for (int32 Target = 0; Target < TargetCount; ++Target)
	{
		const int32 Owner = Header.RateOwner(Target);
		if (Owner == INDEX_NONE)
		{
			return false;
		}
		FRateStream& Stream = Streams[Target];
		if (Owner != Target)
		{
			Stream = Streams[Owner];
			continue;
		}

		if (Size - Reader.Tell() < 4)
		{
			return false;
		}
		int32 BodyBytes = 0;
		Reader << BodyBytes;
		Stream.TrackStart = Reader.Tell();
		if (Reader.IsError() || BodyBytes < 0 || BodyBytes > Size - Stream.TrackStart)
		{
			return false;
		}
		const int64 End = Stream.TrackStart + BodyBytes;
		if (!RateStreams::ReadTracks(Reader, End, Header, Target, Bones))
		{
			return false;
		}
		Stream.TrackEnd = Reader.Tell();
		if (Header.Additive)
		{
			Stream.CurveStart = Stream.TrackEnd;
			if (!RateStreams::ReadCurves(Reader, End, Header.Curves, Curves))
			{
				return false;
			}
			Stream.CurveEnd = End;
		}
		else if (Stream.TrackEnd != End)
		{
			return false;
		}
	}
	if (!Header.Additive)
	{
		const int64 Start = Reader.Tell();
		if (!RateStreams::ReadCurves(Reader, Size, Header.Curves, Curves))
		{
			return false;
		}
		for (FRateStream& Stream : Streams)
		{
			Stream.CurveStart = Start;
			Stream.CurveEnd = Size;
		}
	}
	if (Reader.IsError() || Reader.Tell() != Size)
	{
		return false;
	}
	for (int32 Index = 0; Index < TargetCount; ++Index)
	{
		Out[Index] = Streams[Index];
	}
	return true;
}
} // namespace ModContent::AnimWire
