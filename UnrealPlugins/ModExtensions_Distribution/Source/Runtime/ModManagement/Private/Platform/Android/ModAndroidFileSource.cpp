// Copyright (c) 2026 Nelaric Contributors
// Opens Android picker grants through the system ContentResolver on the calling UE worker.
#include "Platform/ModFileCopy.h"

#include "Android/AndroidJavaEnv.h"
#include "Containers/StringConv.h"
#include "Misc/ScopeExit.h"

namespace Mod::IO::Private
{
namespace
{
// Pending provider exceptions must not escape onto a pooled engine thread.
bool ConsumeException(JNIEnv* Env)
{
	if (!Env->ExceptionCheck())
	{
		return false;
	}
	Env->ExceptionClear();
	return true;
}

jmethodID FindMethod(JNIEnv* Env, const char* ClassName, const char* Name, const char* Signature)
{
	const jclass Class = Env->FindClass(ClassName);
	if (ConsumeException(Env) || !Class)
	{
		return nullptr;
	}
	const jmethodID Method = Env->GetMethodID(Class, Name, Signature);
	return ConsumeException(Env) ? nullptr : Method;
}

jobject ParseUri(JNIEnv* Env, const FString& Source)
{
	const jclass UriClass = Env->FindClass("android/net/Uri");
	if (ConsumeException(Env) || !UriClass)
	{
		return nullptr;
	}
	const jmethodID Parse = Env->GetStaticMethodID(UriClass, "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
	if (ConsumeException(Env) || !Parse)
	{
		return nullptr;
	}
	// NewStringUTF expects modified UTF-8, which differs for supplementary Unicode characters.
	const auto Text = StringCast<UTF16CHAR>(*Source);
	const jstring String = Env->NewString(reinterpret_cast<const jchar*>(Text.Get()), Text.Length());
	if (ConsumeException(Env) || !String)
	{
		return nullptr;
	}
	const jobject Uri = Env->CallStaticObjectMethod(UriClass, Parse, String);
	return ConsumeException(Env) ? nullptr : Uri;
}

jobject OpenDocument(JNIEnv* Env, const FString& Source)
{
	const jobject Activity = Env->NewLocalRef(AndroidJavaEnv::GetGameActivityThis());
	if (ConsumeException(Env) || !Activity)
	{
		return nullptr;
	}
	const jobject Uri = ParseUri(Env, Source);
	const jmethodID GetResolver =
	    FindMethod(Env, "android/content/Context", "getContentResolver", "()Landroid/content/ContentResolver;");
	const jmethodID Open = FindMethod(Env, "android/content/ContentResolver", "openAssetFileDescriptor",
	                                  "(Landroid/net/Uri;Ljava/lang/String;)Landroid/content/res/AssetFileDescriptor;");
	if (!Uri || !GetResolver || !Open)
	{
		return nullptr;
	}
	const jobject Resolver = Env->CallObjectMethod(Activity, GetResolver);
	if (ConsumeException(Env) || !Resolver)
	{
		return nullptr;
	}
	const jstring Mode = Env->NewStringUTF("r");
	if (ConsumeException(Env) || !Mode)
	{
		return nullptr;
	}
	const jobject Descriptor = Env->CallObjectMethod(Resolver, Open, Uri, Mode);
	return ConsumeException(Env) ? nullptr : Descriptor;
}

bool CopyInputStream(FModFileCopy& Copy, JNIEnv* Env, jobject Stream, int64 Length)
{
	const jmethodID Read = FindMethod(Env, "java/io/InputStream", "read", "([BII)I");
	const jbyteArray Bytes = Env->NewByteArray(FModFileCopy::BufferSize);
	if (ConsumeException(Env) || !Bytes || !Read)
	{
		Copy.Error = TEXT("Could not initialize the Android document reader.");
		return false;
	}

	// Use the descriptor's stream so offsets, declared subranges and non-seekable pipes all work.
	const auto ReadBytes = [Env, Stream, Read, Bytes](uint8* Buffer, int32 Capacity) -> int32
	{
		const jint Count = Env->CallIntMethod(Stream, Read, Bytes, 0, Capacity);
		if (ConsumeException(Env) || Count < -1 || Count == 0 || Count > Capacity)
		{
			return -1;
		}
		if (Count == -1)
		{
			return 0;
		}
		Env->GetByteArrayRegion(Bytes, 0, Count, reinterpret_cast<jbyte*>(Buffer));
		return ConsumeException(Env) ? -1 : Count;
	};
	return Copy.CopyStream(Length, ReadBytes);
}
} // namespace

bool FModFileCopy::CopyContentUri(const FString& Source)
{
	// GetJavaEnv attaches this worker as needed. Its lifetime is managed by the engine.
	JNIEnv* Env = AndroidJavaEnv::GetJavaEnv();
	if (!Env)
	{
		Error = TEXT("The Android activity is unavailable for document access.");
		return false;
	}
	if (Env->PushLocalFrame(32) < 0)
	{
		ConsumeException(Env);
		Error = TEXT("Could not allocate Android document references.");
		return false;
	}
	ON_SCOPE_EXIT
	{
		Env->PopLocalFrame(nullptr);
	};

	constexpr const char* Asset = "android/content/res/AssetFileDescriptor";
	const jmethodID GetLength = FindMethod(Env, Asset, "getLength", "()J");
	const jmethodID CreateStream = FindMethod(Env, Asset, "createInputStream", "()Ljava/io/FileInputStream;");
	const jmethodID CloseAsset = FindMethod(Env, Asset, "close", "()V");
	const jmethodID CloseStream = FindMethod(Env, "java/io/InputStream", "close", "()V");
	if (!GetLength || !CreateStream || !CloseAsset || !CloseStream)
	{
		Error = TEXT("Android document stream methods are unavailable.");
		return false;
	}

	const jobject Descriptor = OpenDocument(Env, Source);
	if (!Descriptor)
	{
		Error = TEXT("Could not open the Android document. Check the provider and the picker's read grant.");
		return false;
	}

	const jlong Length = Env->CallLongMethod(Descriptor, GetLength);
	const bool bKnown = !ConsumeException(Env) && Length >= 0;
	const jobject Stream = Env->CallObjectMethod(Descriptor, CreateStream);
	bool bCopied = false;
	if (ConsumeException(Env) || !Stream)
	{
		Error = TEXT("Could not open the Android document stream for reading.");
	}
	else
	{
		bCopied = CopyInputStream(*this, Env, Stream, bKnown ? Length : -1);
		Env->CallVoidMethod(Stream, CloseStream);
		if (ConsumeException(Env) && bCopied)
		{
			Error = TEXT("Could not close the Android document stream.");
			bCopied = false;
		}
	}

	// Closeable.close is idempotent. This also covers stream construction and close failures.
	Env->CallVoidMethod(Descriptor, CloseAsset);
	if (ConsumeException(Env) && bCopied)
	{
		Error = TEXT("Could not close the Android document descriptor.");
		return false;
	}
	return bCopied;
}
} // namespace Mod::IO::Private
