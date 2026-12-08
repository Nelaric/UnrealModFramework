// Copyright (c) 2026 Nelaric Contributors
#include "ModNativeCompile.h"

#include "BinaryInspector.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ModArchiveWriter.h"
#include "ModNativeSources.h"
#include "ModProjectPackage.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace Mod::Editor
{
namespace
{
FString Quote(const FString& Argument)
{
	return FString(TEXT("\"")) + Argument + TEXT("\"");
}

struct FCompilerRecipe
{
	FString Executable;
	FString Prefix;
	FString Compile;
	FString Link;
};

FCompilerRecipe GetCompiler(const FModCookTarget& Target, const FString& SDK, const FString& MacMinimum)
{
	const bool bArm = FCString::Strcmp(Target.Architecture, TEXT("arm64")) == 0;
	const FString Toolchains = SDK / TEXT("Resources/Toolchains");
	if (FCString::Strcmp(Target.Platform, TEXT("Win64")) == 0)
	{
		return {Toolchains / TEXT("Windows/bin") /
		            (bArm ? TEXT("aarch64-w64-mingw32-clang++.exe") : TEXT("x86_64-w64-mingw32-clang++.exe")),
		        {},
		        {},
		        TEXT("-shared -static -Wl,--no-undefined")};
	}
	if (FCString::Strcmp(Target.Platform, TEXT("Mac")) == 0)
	{
		const FString Architecture = bArm ? TEXT("-arch arm64") : TEXT("-arch x86_64");
		const FString Common = Architecture + TEXT(" -mmacosx-version-min=") + Quote(MacMinimum);
		return {TEXT("/usr/bin/xcrun"), TEXT("--sdk macosx clang++ "), Common + TEXT(" -Werror=unguarded-availability"),
		        Common + TEXT(" -dynamiclib -Wl,-undefined,error -Wl,-install_name,@rpath/Extension.dylib")};
	}
	const FString Triple = bArm ? TEXT("aarch64-unknown-linux-gnueabi") : TEXT("x86_64-unknown-linux-gnu");
	const FString Sysroot = Toolchains / TEXT("Linux") / Triple;
	FString Libraries = Sysroot / TEXT("lib64");
	FString Headers = Sysroot / TEXT("include/c++/v1");
	if (!FPaths::FileExists(Libraries / TEXT("libc++.a")))
	{
		const FString Engine = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
		const FString UnrealLibCxx = Engine / TEXT("Source/ThirdParty/Unix/LibCxx");
		Libraries = UnrealLibCxx / TEXT("lib/Unix") / Triple;
		Headers = UnrealLibCxx / TEXT("include/c++/v1");
	}
	const FString Common = TEXT("--target=") + Triple + TEXT(" --sysroot=") + Quote(Sysroot);
	return {Sysroot / TEXT("bin/clang++.exe"),
	        {},
	        Common + TEXT(" -nostdinc++ -isystem ") + Quote(FPaths::GetPath(FPaths::GetPath(Headers))) +
	            TEXT(" -isystem ") + Quote(Headers),
	        Common + TEXT(" -shared -fuse-ld=lld -Wl,-z,defs -Wl,--exclude-libs,ALL -nostdlib++ ") +
	            Quote(Libraries / TEXT("libc++.a")) + TEXT(" ") + Quote(Libraries / TEXT("libc++abi.a")) +
	            TEXT(" -lm -ldl -lpthread")};
}
} // namespace

bool CompileModNative(const FModNativeSources& Sources, const FModCookTarget& Target, const FString& SDK,
                      const FString& MacMinimum, const FString& TargetWork, double Deadline, FString& OutLibrary,
                      FString& OutError)
{
	OutLibrary.Reset();
	if (Sources.Units.IsEmpty())
	{
		return true;
	}
	const FCompilerRecipe Recipe = GetCompiler(Target, SDK, MacMinimum);
	if (!FPaths::FileExists(Recipe.Executable) || !FPaths::FileExists(Sources.SDKHeaders / TEXT("ModExtensionABI.h")) ||
	    !IFileManager::Get().MakeDirectory(*TargetWork, true))
	{
		OutError = TEXT("Missing SDK native compiler or ABI headers for ") + FString(Target.Platform);
		return false;
	}
	const FString IncludeFlags = TEXT(" -I ") + Quote(Sources.SDKHeaders) + TEXT(" -I ") + Quote(Sources.Root) +
	                             TEXT(" -I ") + Quote(Sources.Generated);
	FString Options = IncludeFlags;
	if (!Sources.bReflected)
	{
		Options += TEXT(" -include ") + Quote(Sources.Generated / TEXT("Entry.h"));
	}
	for (const FString& Directory : Sources.IncludeDirectories)
	{
		Options += TEXT(" -I ") + Quote(Directory);
	}
	for (const FString& Macro : Sources.ModuleAPIMacros)
	{
		Options += TEXT(" -D") + Macro + TEXT("=");
	}
	if (FCString::Strcmp(Target.Platform, TEXT("Win64")) != 0)
	{
		Options += TEXT(" -fPIC -fvisibility=hidden");
	}
	FString Objects;
	for (int32 Index = 0; Index < Sources.Units.Num(); ++Index)
	{
		const FString& Unit = Sources.Units[Index];
		const bool bCpp = !FPaths::GetExtension(Unit).Equals(TEXT("c"), ESearchCase::IgnoreCase);
		const FString Object = TargetWork / FString::Printf(TEXT("%d.obj"), Index);
		const FString Arguments = Recipe.Prefix + Recipe.Compile +
		                          (bCpp ? TEXT(" -x c++ -std=c++20") : TEXT(" -x c -std=c17")) + TEXT(" -O2") +
		                          Options + TEXT(" -c ") + Quote(Unit) + TEXT(" -o ") + Quote(Object);
		if (!RunPackagingProcess(Recipe.Executable, Arguments, Deadline, TargetWork))
		{
			OutError = TEXT("Native compiler failed for ") + Unit;
			return false;
		}
		Objects += TEXT(" ") + Quote(Object);
	}

	const FString Library = TargetWork / (FString(TEXT("Extension")) + Target.NativeSuffix);
	if (!RunPackagingProcess(Recipe.Executable,
	                         Recipe.Prefix + Objects + TEXT(" ") + Recipe.Link + TEXT(" -o ") + Quote(Library),
	                         Deadline, TargetWork))
	{
		OutError = TEXT("Native linker failed for ") + FString(Target.Platform) + TEXT("/") + Target.Architecture;
		return false;
	}
#if PLATFORM_MAC
	if (!RunPackagingProcess(TEXT("/usr/bin/codesign"), TEXT("--force --sign - ") + Quote(Library), Deadline,
	                         TargetWork) ||
	    !RunPackagingProcess(TEXT("/usr/bin/codesign"), TEXT("--verify --strict ") + Quote(Library), Deadline,
	                         TargetWork))
	{
		OutError = TEXT("The built macOS extension could not be signed and verified.");
		return false;
	}
#endif
	try
	{
		const int64 Size = IFileManager::Get().FileSize(*Library);
		if (Size <= 0 || Size > 64ll * 1024 * 1024)
		{
			throw std::runtime_error("The native extension is missing or exceeds 64 MiB.");
		}
#if PLATFORM_WINDOWS
		FString NativePath = Library;
		FPaths::MakePlatformFilename(NativePath);
		if (NativePath.StartsWith(TEXT("\\\\")))
		{
			NativePath = TEXT("\\\\?\\UNC\\") + NativePath.Mid(2);
		}
		else
		{
			NativePath = TEXT("\\\\?\\") + NativePath;
		}
		std::ifstream Image(std::filesystem::path(*NativePath), std::ios::binary);
#else
		std::ifstream Image(TCHAR_TO_UTF8(*Library), std::ios::binary);
#endif
		BuildTool::BinaryInspector::ValidateImage(
		    Image, Size, TCHAR_TO_UTF8(Target.Platform), TCHAR_TO_UTF8(Target.Architecture), "DynamicLibrary",
		    Sources.bReflected ? "UMF_RegisterExtensionsV2" : "UMF_RegisterExtensionsV1",
		    Sources.bReflected ? "" : "UMF_RegisterExtensionsV2");
	}
	catch (const std::exception& Error)
	{
		OutError = UTF8_TO_TCHAR(Error.what());
		return false;
	}
	OutLibrary = Library;
	return true;
}
} // namespace Mod::Editor
