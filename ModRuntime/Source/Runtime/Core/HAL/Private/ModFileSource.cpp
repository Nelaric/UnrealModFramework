// Copyright (c) 2026 Nelaric Contributors
// Resolves local source names and streams every supported reader into an exclusively created physical file.
#include "ModFileSource.h"

#include "ModFileCopy.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Mod::IO
{
namespace
{
constexpr int64 MaxSourceBytes = 64ll * 1024 * 1024 * 1024;

int32 HexDigit(ANSICHAR Digit)
{
	if (Digit >= '0' && Digit <= '9')
	{
		return Digit - '0';
	}
	if (Digit >= 'A' && Digit <= 'F')
	{
		return Digit - 'A' + 10;
	}
	return Digit >= 'a' && Digit <= 'f' ? Digit - 'a' + 10 : -1;
}

#if PLATFORM_WINDOWS
bool IsDrivePath(const FString& Path)
{
	return Path.Len() >= 3 && FChar::IsAlpha(Path[0]) && Path[1] == ':' && (Path[2] == '/' || Path[2] == '\\');
}
#endif

// Decode only the path of a local file URL. Ordinary filenames keep literal '%' and '+' characters.
bool DecodeFileUrl(const FString& Source, FString& Path)
{
	FString Encoded = Source.Mid(5);
	if (Encoded.RemoveFromStart(TEXT("//")) && Encoded.StartsWith(TEXT("localhost/")))
	{
		Encoded.RightChopInline(9);
	}
#if PLATFORM_WINDOWS
	// Some Windows pickers omit the leading slash before the drive letter.
	if (IsDrivePath(Encoded))
	{
		Encoded = TEXT("/") + Encoded;
	}
#endif
	if (!Encoded.StartsWith(TEXT("/")) || Encoded.Contains(TEXT("?")) || Encoded.Contains(TEXT("#")))
	{
		return false;
	}

	const FTCHARToUTF8 Utf8(*Encoded);
	TArray<ANSICHAR> Bytes;
	Bytes.Reserve(Utf8.Length());
	for (int32 Index = 0; Index < Utf8.Length(); ++Index)
	{
		if (Utf8.Get()[Index] != '%')
		{
			Bytes.Add(Utf8.Get()[Index]);
			continue;
		}
		if (Utf8.Length() - Index < 3)
		{
			return false;
		}
		const int32 High = HexDigit(Utf8.Get()[Index + 1]);
		const int32 Low = HexDigit(Utf8.Get()[Index + 2]);
		if (High < 0 || Low < 0 || (High == 0 && Low == 0))
		{
			return false;
		}
		Bytes.Add(static_cast<ANSICHAR>((High << 4) | Low));
		Index += 2;
	}

	// Reject malformed UTF-8 instead of opening a filename containing replacement characters.
	const FUTF8ToTCHAR Decoded(Bytes.GetData(), Bytes.Num());
	const FTCHARToUTF8 RoundTrip(Decoded.Get(), Decoded.Length());
	if (RoundTrip.Length() != Bytes.Num() || FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) != 0)
	{
		return false;
	}
	Path = FString(Decoded.Length(), Decoded.Get());
#if PLATFORM_WINDOWS
	Path.RightChopInline(1);
	return IsDrivePath(Path);
#else
	return true;
#endif
}

// Check both plain and decoded paths before asking the OS to resolve anything. In particular,
// an encoded second separator must not turn a local file URL into a UNC path.
bool ResolveLocalPath(FString& Path, bool bForWrite)
{
	if (Path.IsEmpty() || FCString::Strlen(*Path) != Path.Len())
	{
		return false;
	}
#if PLATFORM_WINDOWS
	Path.ReplaceInline(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive);
	if (Path.StartsWith(TEXT("//?/")) && IsDrivePath(Path.Mid(4)))
	{
		Path.RightChopInline(4);
	}
#else
	if (Path.StartsWith(TEXT("\\\\")) || Path.StartsWith(TEXT("/\\")) || Path.StartsWith(TEXT("\\/")))
	{
		return false;
	}
#endif
	if (Path.StartsWith(TEXT("//")))
	{
		return false;
	}

	int32 Colon;
	if (Path.FindChar(':', Colon))
	{
#if PLATFORM_WINDOWS
		if (!IsDrivePath(Path) || Path.Mid(2).Contains(TEXT(":")))
#else
		int32 Slash;
		if (!Path.FindChar('/', Slash) || Colon < Slash)
#endif
		{
			return false;
		}
	}

	// Relative engine paths need the platform's container mapping. Absolute picker paths
	// already name physical files and must not be rebased into the app's sandbox.
	if (FPaths::IsRelative(Path))
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		Path = bForWrite ? Files.ConvertToAbsolutePathForExternalAppForWrite(*Path)
		                 : Files.ConvertToAbsolutePathForExternalAppForRead(*Path);
	}
#if PLATFORM_WINDOWS
	FPaths::MakePlatformFilename(Path);
	return IsDrivePath(Path) && ::GetDriveTypeW(*Path.Left(3)) != DRIVE_REMOTE;
#else
	return Path.StartsWith(TEXT("/")) && !Path.StartsWith(TEXT("//"));
#endif
}

bool CopySource(Private::FModFileCopy& Copy, const FString& Source)
{
	if (Source.IsEmpty() || FCString::Strlen(*Source) != Source.Len())
	{
		Copy.Error = TEXT("The Mod source is empty or contains a null character.");
		return false;
	}
#if PLATFORM_ANDROID
	if (Source.StartsWith(TEXT("content://")))
	{
		if (Source.Len() == 10 || Source[10] == '/' || Source[10] == '?' || Source[10] == '#')
		{
			Copy.Error = TEXT("The content URI has no provider authority.");
			return false;
		}
		return Copy.CopyContentUri(TEXT("content://") + Source.Mid(10));
	}
#elif PLATFORM_MAC || PLATFORM_IOS
	if (Source.StartsWith(Private::FModFileCopy::PickerPrefix))
	{
		return Copy.CopyAppleFile(Source, FString());
	}
#endif

	FString Path = Source;
	const bool bFileUrl = Source.StartsWith(TEXT("file:"));
	if ((bFileUrl && !DecodeFileUrl(Source, Path)) || !ResolveLocalPath(Path, false))
	{
		Copy.Error = TEXT("The Mod source must be a local file or a supported document selection.");
		return false;
	}
#if PLATFORM_MAC || PLATFORM_IOS
	if (bFileUrl)
	{
		return Copy.CopyAppleFile(Source, Path);
	}
#endif
	return Copy.CopyPhysicalFile(Path);
}

#if PLATFORM_WINDOWS
using FOutputHandle = HANDLE;

FString WindowsPath(const FString& Path)
{
	if (Path.Len() < MAX_PATH)
	{
		return Path;
	}
	FString Absolute = FPaths::ConvertRelativePathToFull(Path);
	FPaths::MakePlatformFilename(Absolute);
	return TEXT("\\\\?\\") + Absolute;
}
#else
using FOutputHandle = int;
#endif

bool WriteChunk(FOutputHandle Output, const uint8* Bytes, int32 Count)
{
	while (Count > 0)
	{
#if PLATFORM_WINDOWS
		DWORD Written = 0;
		if (!::WriteFile(Output, Bytes, static_cast<DWORD>(Count), &Written, nullptr) || Written == 0)
#else
		const ssize_t Written = ::write(Output, Bytes, Count);
		if (Written < 0 && errno == EINTR)
		{
			continue;
		}
		if (Written <= 0)
#endif
		{
			return false;
		}
		Bytes += Written;
		Count -= static_cast<int32>(Written);
	}
	return true;
}

bool Transfer(Private::FModFileCopy& Copy, FOutputHandle Output, int64 Total, TFunctionRef<int32(uint8*, int32)> Read)
{
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(Private::FModFileCopy::BufferSize);
	int64 Copied = 0;
	const int64 Limit = Total >= 0 ? Total : MaxSourceBytes;
	for (;;)
	{
		// Probe one byte past the limit so a growing file or oversized pipe cannot succeed by truncation.
		const int32 Capacity = static_cast<int32>(FMath::Min<int64>(Buffer.Num(), Limit - Copied + 1));
		const int32 Count = Read(Buffer.GetData(), Capacity);
		if (Count < 0 || Count > Capacity)
		{
			Copy.Error = TEXT("Could not read the Mod source. Check that read access is still available.");
			return false;
		}
		if (Count == 0 && (Total < 0 || Copied == Total))
		{
			return true;
		}
		if (Copied + Count > MaxSourceBytes)
		{
			Copy.Error = TEXT("The Mod source exceeds 64 GiB.");
			return false;
		}
		if (Count == 0 || Copied + Count > Limit)
		{
			Copy.Error = TEXT("The Mod source length changed during import.");
			return false;
		}
		if (!WriteChunk(Output, Buffer.GetData(), Count))
		{
			Copy.Error = TEXT("Could not write the partial Mod file. Check available storage and permissions.");
			return false;
		}
		Copied += Count;
		if (!Copy.Progress(Copied, Total))
		{
			Copy.Error = TEXT("Mod import canceled.");
			return false;
		}
	}
}
} // namespace

bool Private::FModFileCopy::CopyPhysicalFile(const FString& Path)
{
#if PLATFORM_WINDOWS
	const HANDLE File = ::CreateFileW(*WindowsPath(Path), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
	                                  FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		Error = TEXT("Could not open the local Mod source. Check the path and read permission.");
		return false;
	}
	ON_SCOPE_EXIT
	{
		::CloseHandle(File);
	};
	LARGE_INTEGER Size;
	if (::GetFileType(File) != FILE_TYPE_DISK || !::GetFileSizeEx(File, &Size) || Size.QuadPart < 0)
	{
		Error = TEXT("The Mod source is not a readable disk file.");
		return false;
	}
	return CopyStream(Size.QuadPart,
	                  [File](uint8* Buffer, int32 Capacity)
	                  {
		                  DWORD Count = 0;
		                  return ::ReadFile(File, Buffer, Capacity, &Count, nullptr) ? static_cast<int32>(Count) : -1;
	                  });
#else
	// Avoid blocking on a named pipe before fstat can reject non-file selections.
	const int File = ::open(TCHAR_TO_UTF8(*Path), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (File < 0)
	{
		Error = TEXT("Could not open the local Mod source. Check the path and read permission.");
		return false;
	}
	ON_SCOPE_EXIT
	{
		::close(File);
	};
	struct stat Status;
	if (::fstat(File, &Status) != 0 || !S_ISREG(Status.st_mode) || Status.st_size < 0)
	{
		Error = TEXT("The Mod source is not a readable regular file.");
		return false;
	}
	return CopyStream(Status.st_size,
	                  [File](uint8* Buffer, int32 Capacity)
	                  {
		                  ssize_t Count;
		                  do
		                  {
			                  Count = ::read(File, Buffer, Capacity);
		                  } while (Count < 0 && errno == EINTR);
		                  return static_cast<int32>(Count);
	                  });
#endif
}

bool Private::FModFileCopy::CopyStream(int64 Total, TFunctionRef<int32(uint8*, int32)> Read)
{
	if (Total > MaxSourceBytes)
	{
		Error = TEXT("The Mod source exceeds 64 GiB.");
		return false;
	}
	if (!ResolveLocalPath(Destination, true))
	{
		Error = TEXT("The partial Mod file must have a local physical path.");
		return false;
	}
	if (!Progress(0, Total))
	{
		Error = TEXT("Mod import canceled.");
		return false;
	}
	const FString Directory = FPaths::GetPath(Destination);
	if (!IPlatformFile::GetPlatformPhysical().CreateDirectoryTree(*Directory))
	{
		Error = TEXT("Could not create the Mod storage directory. Check available storage and permissions.");
		return false;
	}

	// Exclusive creation also protects the source if the two paths alias each other.
#if PLATFORM_WINDOWS
	const HANDLE Output = ::CreateFileW(*WindowsPath(Destination), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
	                                    FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Output == INVALID_HANDLE_VALUE)
#else
	const int Output = ::open(TCHAR_TO_UTF8(*Destination), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (Output < 0)
#endif
	{
		Error = TEXT("Could not create a new partial Mod file. Check for an existing file or denied write access.");
		return false;
	}
	bCreated = true;
	const bool bCopied = Transfer(*this, Output, Total, Read);
	// Some filesystems defer disk-full errors until sync or close. Always close before rollback.
#if PLATFORM_WINDOWS
	const bool bFlushed = bCopied && ::FlushFileBuffers(Output);
	const bool bClosed = ::CloseHandle(Output) != 0;
#else
	const bool bFlushed = bCopied && ::fsync(Output) == 0;
	const bool bClosed = ::close(Output) == 0;
#endif
	if (bCopied && (!bFlushed || !bClosed))
	{
		Error = TEXT("Could not finish writing the partial Mod file. Check available storage.");
		return false;
	}
	return bCopied;
}

FString ModStorageDirectory()
{
	// Keep installed content outside the project, installation directory and signed app bundle.
#if PLATFORM_ANDROID
	FString Root = FPaths::ProjectPersistentDownloadDir();
#else
	FString Root = FPlatformProcess::UserSettingsDir();
	if (!Root.IsEmpty())
	{
		Root /= FApp::GetProjectName();
	}
#endif
	if (Root.IsEmpty())
	{
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		Root = Files.ConvertToAbsolutePathForExternalAppForWrite(*FPaths::ProjectSavedDir());
	}
#if PLATFORM_IOS
	// UE recognizes /var/... as physical and otherwise prepends the container root again.
	if (Root.StartsWith(TEXT("/private/var/"), ESearchCase::CaseSensitive))
	{
		Root.RightChopInline(8);
	}
#endif
	return FPaths::ConvertRelativePathToFull(Root / TEXT("ModStorage"));
}

bool CopyModSource(const FString& Source, const FString& Destination, TFunctionRef<bool(int64, int64)> Progress,
                   FString& Error)
{
	Error.Reset();
	Private::FModFileCopy Copy{Destination, Progress, Error};
	if (CopySource(Copy, Source))
	{
		return true;
	}
	if (Copy.bCreated)
	{
#if PLATFORM_WINDOWS
		const bool bRemoved = ::DeleteFileW(*WindowsPath(Copy.Destination)) != 0;
#else
		const bool bRemoved = ::unlink(TCHAR_TO_UTF8(*Copy.Destination)) == 0;
#endif
		if (!bRemoved)
		{
			Error += TEXT(" Could not remove the incomplete destination.");
		}
	}
	return false;
}
} // namespace Mod::IO
