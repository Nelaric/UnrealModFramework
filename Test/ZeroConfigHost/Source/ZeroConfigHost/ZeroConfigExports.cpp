// Copyright (c) 2026 Nelaric Contributors
#include "ZeroConfigExports.h"

int32 UZeroConfigExports::GetCount() const
{
	return Count;
}

int32 UZeroConfigExports::ChangeCount(int32 Delta)
{
	Count += Delta;
	return Count;
}

void UZeroConfigExports::CountChanged(int32)
{
}
