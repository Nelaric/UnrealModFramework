// Copyright (c) 2026 Nelaric Contributors
/** @file ModCacheTrust.cpp
 * @brief Keeps a private authentication key outside the data cache.
 * @details Protects against replacement of cache files. The host process
 * and the credentials of the current OS user must be trusted.
 */
#include "ModCacheTrust.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModDerivedData.h"

THIRD_PARTY_INCLUDES_START
// OpenSSL's UI typedef conflicts with UE's UI reflection namespace in a shared PCH.
#pragma push_macro("UI")
#undef UI
#define UI OPENSSL_UI
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#pragma pop_macro("UI")
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <dpapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_LINUX || PLATFORM_MAC || PLATFORM_ANDROID
#if PLATFORM_ANDROID
#include "Android/AndroidJavaEnv.h"
#endif
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ModContent::CacheTrust
{
namespace
{
constexpr int32 SecretSize = 32;

#if PLATFORM_WINDOWS
// DPAPI binds the random secret to the current Windows user without prompting.
bool ProtectedBlob(TArray<uint8>& Bytes, bool bEncrypt)
{
	DATA_BLOB Input{static_cast<unsigned long>(Bytes.Num()), Bytes.GetData()};
	DATA_BLOB Output{};
	const bool bSuccess =
	    bEncrypt ? !!CryptProtectData(&Input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output)
	             : !!CryptUnprotectData(&Input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output);
	if (!bSuccess)
	{
		return false;
	}

	const bool bValid = bEncrypt ? Output.cbData > 0 && Output.cbData <= 4096 : Output.cbData == SecretSize;
	if (bValid)
	{
		OPENSSL_cleanse(Bytes.GetData(), Bytes.Num());
		Bytes.Reset();
		Bytes.Append(Output.pbData, static_cast<int32>(Output.cbData));
	}
	OPENSSL_cleanse(Output.pbData, Output.cbData);
	LocalFree(Output.pbData);
	return bValid;
}
#endif

#if PLATFORM_WINDOWS || PLATFORM_IOS
bool LoadOrCreateSecret(const FString& Id, TArray<uint8>& Secret)
{
#if PLATFORM_WINDOWS
	FSystemWideCriticalSection Guard(TEXT("UMF.DerivedData.") + Id, FTimespan::FromSeconds(2));
	if (!Guard.IsValid())
	{
		return false;
	}
#endif
	// UE maps this store to HKCU or the app's sandboxed user defaults.
	const FString Store = TEXT("UnrealModFramework");
	const FString Section = TEXT("DerivedDataV1");
	FString Encoded;
	if (FPlatformMisc::GetStoredValue(Store, Section, Id, Encoded))
	{
		if (Encoded.Len() > 8192 || !FBase64::Decode(Encoded, Secret))
		{
			return false;
		}
#if PLATFORM_WINDOWS
		if (Secret.IsEmpty() || !ProtectedBlob(Secret, false))
		{
			return false;
		}
#endif
		return Secret.Num() == SecretSize;
	}
	Secret.SetNumUninitialized(SecretSize);
	if (RAND_bytes(Secret.GetData(), SecretSize) != 1)
	{
		return false;
	}
#if PLATFORM_WINDOWS
	TArray<uint8> Protected = Secret;
	if (!ProtectedBlob(Protected, true))
	{
		OPENSSL_cleanse(Protected.GetData(), Protected.Num());
		return false;
	}
	Encoded = FBase64::Encode(Protected);
#else
	Encoded = FBase64::Encode(Secret);
#endif
	return FPlatformMisc::SetStoredValue(Store, Section, Id, Encoded);
}
#elif PLATFORM_MAC || PLATFORM_LINUX || PLATFORM_ANDROID
FString SecretDirectory()
{
#if PLATFORM_ANDROID
	// UE's Android stored-value lookup can fall back to a generic ini file. Resolve the app's
	// internal, non-backed-up sandbox instead, even when the game is installed on external storage.
	jobject Activity = AndroidJavaEnv::GetGameActivityThis();
	JNIEnv* Env = Activity ? AndroidJavaEnv::GetJavaEnv() : nullptr;
	if (!Env || Env->ExceptionCheck())
	{
		return {};
	}
	if (Env->PushLocalFrame(8) != 0)
	{
		Env->ExceptionClear();
		return {};
	}
	ON_SCOPE_EXIT
	{
		if (Env->ExceptionCheck())
		{
			Env->ExceptionClear();
		}
		Env->PopLocalFrame(nullptr);
	};
	auto Call = [Env](jobject Object, const char* Name, const char* Signature) -> jobject
	{
		jclass Class = Env->GetObjectClass(Object);
		jmethodID Method = Class ? Env->GetMethodID(Class, Name, Signature) : nullptr;
		return Method ? Env->CallObjectMethod(Object, Method) : nullptr;
	};
	jobject Folder = Call(Activity, "getNoBackupFilesDir", "()Ljava/io/File;");
	if (!Folder || Env->ExceptionCheck())
	{
		return {};
	}
	jstring Path = static_cast<jstring>(Call(Folder, "getAbsolutePath", "()Ljava/lang/String;"));
	return Path && !Env->ExceptionCheck() ? FJavaHelper::FStringFromParam(Env, Path) : FString();
#else
	const FString Base = FPlatformProcess::UserSettingsDir();
	return !Base.IsEmpty() && IPlatformFile::GetPlatformPhysical().CreateDirectoryTree(*Base) ? Base : FString();
#endif
}

bool LockSecret(int File)
{
	// Another process can be installing the first key. Wait for its short write and flush,
	// but a stale helper must not stall the game indefinitely.
	const double Deadline = FPlatformTime::Seconds() + 2.0;
	while (::flock(File, LOCK_EX | LOCK_NB) != 0)
	{
		if ((errno != EWOULDBLOCK && errno != EINTR) || FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}
		FPlatformProcess::SleepNoStats(0.01f);
	}
	return true;
}

bool LoadOrCreateSecret(const FString& Id, TArray<uint8>& Secret)
{
	// Require an owner-only regular file under a private directory outside the derived data.
	const FString Base = SecretDirectory();
	if (Base.IsEmpty() || FPaths::IsRelative(Base))
	{
		return false;
	}
	const FString Path = Base / TEXT("UMFDerivedDataKeys");
	if (::mkdir(TCHAR_TO_UTF8(*Path), 0700) != 0 && errno != EEXIST)
	{
		return false;
	}
	const int Directory = ::open(TCHAR_TO_UTF8(*Path), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (Directory < 0)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		::close(Directory);
	};
	struct stat DirectoryInfo = {};
	if (::fstat(Directory, &DirectoryInfo) != 0 || DirectoryInfo.st_uid != ::geteuid() ||
	    (DirectoryInfo.st_mode & 0077) != 0)
	{
		return false;
	}
	const int File =
	    ::openat(Directory, TCHAR_TO_UTF8(*Id), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
	if (File < 0)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		::close(File);
	};
	struct stat Info = {};
	if (!LockSecret(File) || ::fstat(File, &Info) != 0 || !S_ISREG(Info.st_mode) || Info.st_uid != ::geteuid() ||
	    Info.st_nlink != 1 || (Info.st_mode & 0077) != 0)
	{
		return false;
	}
	Secret.SetNumUninitialized(SecretSize);
	if (Info.st_size == 0)
	{
		return RAND_bytes(Secret.GetData(), SecretSize) == 1 &&
		       ::write(File, Secret.GetData(), SecretSize) == SecretSize && ::fsync(File) == 0;
	}
	return Info.st_size == SecretSize && ::read(File, Secret.GetData(), SecretSize) == SecretSize;
}
#endif

/// Immutable secret shared by workers and cleared at module unload.
class FCacheSecret
{
public:
	FCacheSecret()
	{
#if PLATFORM_WINDOWS || PLATFORM_ANDROID || PLATFORM_IOS || PLATFORM_MAC || PLATFORM_LINUX
		const FString Id = CacheKey({TEXT("UMF.DerivedData.Key.1"), FApp::GetProjectName()});
		if (!Id.IsEmpty() && LoadOrCreateSecret(Id, Bytes))
		{
			return;
		}
#endif
		// Losing access to protected storage must cause misses, never unauthenticated cache hits.
		Bytes.SetNumUninitialized(SecretSize);
		if (RAND_bytes(Bytes.GetData(), SecretSize) != 1)
		{
			Bytes.Reset();
		}
	}

	~FCacheSecret()
	{
		if (!Bytes.IsEmpty())
		{
			OPENSSL_cleanse(Bytes.GetData(), Bytes.Num());
		}
	}

	bool Authenticate(TConstArrayView<uint8> Record, uint8 (&Tag)[TagSize]) const
	{
		unsigned int Size = 0;
		return !Bytes.IsEmpty() &&
		       HMAC(EVP_sha256(), Bytes.GetData(), Bytes.Num(), Record.GetData(), Record.Num(), Tag, &Size) &&
		       Size == TagSize;
	}

private:
	TArray<uint8> Bytes;
};

const FCacheSecret& GetSecret()
{
	static const FCacheSecret Secret;
	return Secret;
}
} // namespace

bool Seal(TArray<uint8>& Record)
{
	uint8 Tag[TagSize];
	if (!GetSecret().Authenticate(Record, Tag))
	{
		return false;
	}
	Record.Append(Tag, TagSize);
	return true;
}

bool Verify(TConstArrayView<uint8> Record)
{
	uint8 Tag[TagSize];
	return Record.Num() > TagSize && GetSecret().Authenticate(Record.LeftChop(TagSize), Tag) &&
	       CRYPTO_memcmp(Tag, Record.GetData() + Record.Num() - TagSize, TagSize) == 0;
}
} // namespace ModContent::CacheTrust
