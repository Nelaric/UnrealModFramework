// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
namespace Mod::Tests
{
/// Compare the same operation and input sequence. Alternate run order and check both accumulated results.
template <typename U, typename B>
bool MeasurePair(FAutomationTestBase& T, const FString& Name, int32 N, U Umf, B Baseline, int64 Expected)
{
	auto Sample = [&](auto&& Call, double& Ns)
	{
		int64 Sum = 0;
		double Start = FPlatformTime::Seconds();
		for (int32 I = 0; I < N; ++I)
			Sum += Call(I);
		Ns = (FPlatformTime::Seconds() - Start) * 1e9 / N;
		return Sum;
	};
	TArray<double> UTimes, BTimes;
	for (int32 I = -1; I < 7; ++I)
	{
		double X = 0, Y = 0;
		int64 UX, BY;
		if (I % 2)
		{
			UX = Sample(Umf, X);
			BY = Sample(Baseline, Y);
		}
		else
		{
			BY = Sample(Baseline, Y);
			UX = Sample(Umf, X);
		}
		if (!T.TestEqual(TEXT("UMF workload checksum"), UX, Expected) ||
		    !T.TestEqual(TEXT("Native workload checksum"), BY, Expected))
			return false;
		if (I >= 0)
		{
			UTimes.Add(X);
			BTimes.Add(Y);
		}
	}
	UTimes.Sort();
	BTimes.Sort();
	T.AddInfo(FString::Printf(TEXT("Measurement %s n=%d samples=7 UMF=%.2f ns/op native=%.2f ns/op"), *Name, N,
	                          UTimes[3], BTimes[3]));
	return true;
}
} // namespace Mod::Tests
