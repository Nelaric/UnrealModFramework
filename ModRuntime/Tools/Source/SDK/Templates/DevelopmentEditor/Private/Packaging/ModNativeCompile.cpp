// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.cpp
 * @brief Builds a core WASM module from a frozen SDK source set and its generated entry.
 */
#include "ModNativeCompile.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "ModNativeSources.h"
#include "ModSdkPackageData.h"
#include "Serialization/JsonSerializer.h"

namespace Mod::Editor
{
namespace
{
// Every path is relative to this copy of the SDK. No PATH or Engine compiler fallback.
struct FWasmTools
{
	FString Compiler;
	FString Linker;
	FString ResourceDir;
	FString Sysroot;
	TArray<FString> CxxIncludes;
	TArray<FString> Libraries;

	bool Resolve(const FString& SDK, FString& OutError)
	{
		const FString Root = FPaths::ConvertRelativePathToFull(SDK / TEXT("Resources/Toolchains/Wasm"));
#if PLATFORM_WINDOWS
		Compiler = Root / TEXT("bin/clang++.exe");
		Linker = Root / TEXT("bin/wasm-ld.exe");
#else
		Compiler = Root / TEXT("bin/clang++");
		Linker = Root / TEXT("bin/wasm-ld");
#endif
		ResourceDir = Root / TEXT("lib/clang");
		// The SDK publisher preserves the three libc++ search layers in
		// this order. Keep the compiler independent of its process directory.
		Sysroot = Root / TEXT("sys");
		CxxIncludes = {Sysroot / TEXT("cxx"), Sysroot / TEXT("target-cxx"), Sysroot / TEXT("common-cxx")};
		const FString Lib = Sysroot / TEXT("lib");
		Libraries = {Root / TEXT("lib/ModWasmAbort.o"), Lib / TEXT("noeh/libc++.a"), Lib / TEXT("noeh/libc++abi.a"),
		             Lib / TEXT("libc.a"), ResourceDir / TEXT("libclang_rt.builtins.a")};
		TArray<FString> Required = {Compiler, Linker, ResourceDir / TEXT("include/stddef.h"),
		                            Sysroot / TEXT("include/wasm32-wasip1/stdlib.h")};
		Required.Append(Libraries);
		for (const TCHAR* Header : {TEXT("__config_site"), TEXT("__verbose_abort"), TEXT("span"), TEXT("string")})
		{
			const auto* Directory = CxxIncludes.FindByPredicate([&](const FString& Include)
			                                                    { return FPaths::FileExists(Include / Header); });
			if (!Directory)
			{
				OutError = FString(TEXT("Missing SDK wasm32 libc++ header: ")) + Header;
				return false;
			}
			Required.Add(*Directory / Header);
		}
		for (const FString& File : Required)
		{
			if (IFileManager::Get().FileSize(*File) <= 0)
			{
				OutError = TEXT("Missing SDK wasm32 compiler or runtime dependency: ") + File;
				return false;
			}
		}
		return true;
	}
};

// Use the producer's names verbatim. ModWASM owns the full ABI and signature checks.
struct FWasmInterface
{
	FString Module;
	TSet<FString> Imports;
	TSet<FString> Exports;

	bool Read(const FModNativeSources& Sources)
	{
		FString Text;
		for (const char* Chunk : AuthorSettings)
		{
			Text += UTF8_TO_TCHAR(Chunk);
		}
		TSharedPtr<FJsonObject> Settings;
		const TSharedPtr<FJsonObject>* Wasm = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Functions = nullptr;
		FString FactoryPrefix;
		TArray<FString> Names;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Settings) || !Settings.IsValid() ||
		    !Settings->TryGetObjectField(TEXT("wasm"), Wasm) || !(*Wasm)->TryGetStringField(TEXT("module"), Module) ||
		    Module.IsEmpty() || !(*Wasm)->TryGetStringField(TEXT("factoryPrefix"), FactoryPrefix) ||
		    FactoryPrefix.IsEmpty() || !(*Wasm)->TryGetStringArrayField(TEXT("imports"), Names) ||
		    !(*Wasm)->TryGetArrayField(TEXT("exports"), Functions) || Functions->IsEmpty())
		{
			return false;
		}
		for (const FString& Name : Names)
		{
			Imports.Add(Name);
		}
		for (const auto& Function : *Functions)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Name;
			if (!Function->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty())
			{
				return false;
			}
			Exports.Add(Name);
		}
		for (const auto& Implementation : Sources.Implementations)
		{
			const TSharedPtr<FJsonObject>* Record = nullptr;
			FString Entry;
			if (!Implementation.IsValid() || !Implementation->TryGetObject(Record) ||
			    !(*Record)->TryGetStringField(TEXT("entry"), Entry) ||
			    !Entry.StartsWith(FactoryPrefix, ESearchCase::CaseSensitive) || Exports.Contains(Entry))
			{
				return false;
			}
			Exports.Add(Entry);
		}
		return true;
	}
};

// Read only the linked module's section boundaries and external names. A static
// runtime library can introduce system imports even with strict undefined-symbol linking.
struct FWasmBytes
{
	const uint8* Cursor;
	const uint8* End;

	bool ReadSize(uint32& Out)
	{
		Out = 0;
		for (uint32 Shift = 0; Shift <= 28 && Cursor < End; Shift += 7)
		{
			const uint8 Byte = *Cursor++;
			if (Shift == 28 && Byte > 15)
			{
				return false;
			}
			Out |= static_cast<uint32>(Byte & 0x7f) << Shift;
			if ((Byte & 0x80) == 0)
			{
				return true;
			}
		}
		return false;
	}

	bool ReadName(FString& Out)
	{
		uint32 Length;
		if (!ReadSize(Length) || Length > static_cast<uint32>(End - Cursor))
		{
			return false;
		}
		const FUTF8ToTCHAR Name(reinterpret_cast<const ANSICHAR*>(Cursor), static_cast<int32>(Length));
		Out = FString(Name.Length(), Name.Get());
		Cursor += Length;
		return true;
	}
};

bool CheckImports(FWasmBytes Section, const FWasmInterface& Interface, FString& OutError)
{
	uint32 Count;
	if (!Section.ReadSize(Count))
	{
		return false;
	}
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FString Module, Symbol;
		if (!Section.ReadName(Module) || !Section.ReadName(Symbol) || Section.Cursor == Section.End)
		{
			return false;
		}
		if (*Section.Cursor++ != 0 || !Module.Equals(Interface.Module, ESearchCase::CaseSensitive) ||
		    !Interface.Imports.Contains(Symbol))
		{
			OutError = FString::Printf(TEXT("Unsupported wasm32 runtime dependency: %s.%s"), *Module, *Symbol);
			return false;
		}
		uint32 Type;
		if (!Section.ReadSize(Type))
		{
			return false;
		}
	}
	return Section.Cursor == Section.End;
}

bool CheckExports(FWasmBytes Section, const FWasmInterface& Interface, FString& OutError)
{
	uint32 Count;
	if (!Section.ReadSize(Count))
	{
		return false;
	}
	auto Missing = Interface.Exports;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FString Name;
		if (!Section.ReadName(Name) || Section.Cursor == Section.End)
		{
			return false;
		}
		const uint8 Kind = *Section.Cursor++;
		uint32 Entry;
		if (!Section.ReadSize(Entry))
		{
			return false;
		}
		if (Kind == 0 && !Missing.Remove(Name))
		{
			OutError = TEXT("Unexpected WASM function export: ") + Name;
			return false;
		}
		if (Kind != 0 && (Kind != 2 || !Name.Equals(TEXT("memory"), ESearchCase::CaseSensitive)))
		{
			OutError = TEXT("Unexpected WASM resource export: ") + Name;
			return false;
		}
	}
	for (const FString& Name : Missing)
	{
		OutError = TEXT("Missing generated WASM function export: ") + Name;
		return false;
	}
	return Section.Cursor == Section.End;
}

bool CheckLinkedModule(const FString& File, const FWasmInterface& Interface, FString& OutError)
{
	constexpr uint8 Header[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
	TArray<uint8> Bytes;
	OutError = TEXT("Invalid or incomplete core WASM output: ") + File;
	if (!FFileHelper::LoadFileToArray(Bytes, *File) || Bytes.Num() < static_cast<int32>(sizeof(Header)) ||
	    FMemory::Memcmp(Bytes.GetData(), Header, sizeof(Header)) != 0)
	{
		return false;
	}
	bool bExports = false;
	FWasmBytes Module{Bytes.GetData() + sizeof(Header), Bytes.GetData() + Bytes.Num()};
	while (Module.Cursor < Module.End)
	{
		const uint8 Id = *Module.Cursor++;
		uint32 Length;
		if (!Module.ReadSize(Length) || Length > static_cast<uint32>(Module.End - Module.Cursor))
		{
			return false;
		}
		const FWasmBytes Section{Module.Cursor, Module.Cursor + Length};
		Module.Cursor += Length;
		if (Id == 8)
		{
			OutError = TEXT("Mod WASM must use explicit SDK initialization, not a start section.");
			return false;
		}
		if (Id == 2 && !CheckImports(Section, Interface, OutError))
		{
			return false;
		}
		if (Id == 7)
		{
			if (bExports || !CheckExports(Section, Interface, OutError))
			{
				return false;
			}
			bExports = true;
		}
	}
	return bExports;
}

bool RunWasmTool(const FString& Tool, const FString& Directory, const TArray<FString>& Arguments, const FString& Action,
                 double Deadline, FString& OutError)
{
	if (FPlatformTime::Seconds() >= Deadline)
	{
		OutError = TEXT("Packaging deadline expired before ") + Action;
		return false;
	}
	// One argument per line avoids the host command-line length limit when many
	// implementation units share a module. The compiler and linker run serially.
	FString Response;
	for (FString Argument : Arguments)
	{
		if (Argument.Contains(TEXT("\"")) || Argument.Contains(TEXT("\r")) || Argument.Contains(TEXT("\n")))
		{
			OutError = TEXT("Invalid wasm32 tool argument: ") + Argument;
			return false;
		}
		Argument.ReplaceInline(TEXT("\\"), TEXT("/"));
		Response += TEXT("\"") + Argument + TEXT("\"\n");
	}
	const FString File = Directory / TEXT("arguments.rsp");
	if (!FFileHelper::SaveStringToFile(Response, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = TEXT("Cannot write wasm32 response file: ") + File;
		return false;
	}

	TAtomic<bool> bDone{false};
	int32 ExitCode = INDEX_NONE;
	FString Diagnostics;
	// UE's Unix launcher can inherit the editor's working directory.
	// Quote the complete response argument and use absolute paths for
	// every input and output so both tool invocations stay in this job.
	FMonitoredProcess Process(Tool, TEXT("\"@") + File + TEXT("\""), Directory, true);
	Process.OnOutput().BindLambda(
	    [&Diagnostics](const FString& Line)
	    {
		    UE_LOG(LogTemp, Display, TEXT("%s"), *Line);
		    if (Diagnostics.Len() < 16384)
		    {
			    Diagnostics += Line.Left(16384 - Diagnostics.Len()) + TEXT("\n");
		    }
	    });
	Process.OnCompleted().BindLambda(
	    [&](int32 Code)
	    {
		    ExitCode = Code;
		    bDone.Store(true);
	    });
	Process.OnCanceled().BindLambda([&bDone] { bDone.Store(true); });
	if (!Process.Launch())
	{
		OutError = TEXT("Cannot launch ") + Tool + TEXT(" for ") + Action;
		return false;
	}
	bool bTimedOut = false;
	while (!bDone.Load())
	{
		Process.Update();
		if (!bTimedOut && FPlatformTime::Seconds() >= Deadline)
		{
			bTimedOut = true;
			Process.Cancel(true);
		}
		FPlatformProcess::Sleep(0.02f);
	}
	if (bTimedOut || FPlatformTime::Seconds() >= Deadline)
	{
		OutError = TEXT("Packaging deadline expired during ") + Action;
		return false;
	}
	if (ExitCode != 0)
	{
		OutError = FString::Printf(TEXT("Failed to %s (exit %d):\n%s"), *Action, ExitCode, *Diagnostics);
		return false;
	}
	return true;
}

TArray<FString> CompileOptions(const FModNativeSources& Sources, const FWasmTools& Tools)
{
	// Keep RTTI for SDK object projections. The single-threaded runtime uses
	// trap-based error handling and its matching no-exceptions libc++ headers.
	TArray<FString> Options = {TEXT("--no-default-config"),
	                           TEXT("--target=wasm32-wasip1"),
	                           TEXT("-O2"),
	                           TEXT("-ffunction-sections"),
	                           TEXT("-fdata-sections"),
	                           TEXT("-fvisibility=hidden"),
	                           TEXT("-resource-dir"),
	                           Tools.ResourceDir,
	                           TEXT("--sysroot=") + Tools.Sysroot,
	                           TEXT("-nostdinc")};
	for (const FString& Directory : {Sources.SDKHeaders, Sources.Root, Sources.Generated})
	{
		Options.Add(TEXT("-I"));
		Options.Add(FPaths::ConvertRelativePathToFull(Directory));
	}
	for (const FString& Directory : Sources.IncludeDirectories)
	{
		Options.Add(TEXT("-I"));
		Options.Add(FPaths::ConvertRelativePathToFull(Directory));
	}
	for (const FString& Macro : Sources.ModuleAPIMacros)
	{
		Options.Add(TEXT("-D") + Macro + TEXT("="));
	}
	return Options;
}

void AddLanguageOptions(TArray<FString>& Options, const FWasmTools& Tools, bool bCpp)
{
	const FString Include = Tools.Sysroot / TEXT("include");
	const FString Target = Include / TEXT("wasm32-wasip1");
	const auto SystemInclude = [&Options](const FString& Directory)
	{
		Options.Add(TEXT("-isystem"));
		Options.Add(Directory);
	};
	if (bCpp)
	{
		Options.Append({TEXT("-x"), TEXT("c++"), TEXT("-std=c++20"), TEXT("-fno-exceptions"), TEXT("-frtti")});
		for (const FString& Directory : Tools.CxxIncludes)
		{
			SystemInclude(Directory);
		}
	}
	else
	{
		Options.Append({TEXT("-x"), TEXT("c"), TEXT("-std=c17")});
	}
	SystemInclude(Tools.ResourceDir / TEXT("include"));
	SystemInclude(Target);
	SystemInclude(Include);
}
} // namespace

bool CompileModWasm(const FModNativeSources& Sources, const FString& SDK, const FString& Work, double Deadline,
                    FString& OutWasm, FString& OutError)
{
	OutWasm.Reset();
	OutError.Reset();
	if (Sources.Units.IsEmpty() || Sources.Implementations.IsEmpty())
	{
		OutError = TEXT("No prepared C++ SDK compilation units. Skip CompileModWasm for Blueprint-only packages.");
		return false;
	}
	if (FPlatformTime::Seconds() >= Deadline)
	{
		OutError = TEXT("Packaging deadline expired before WASM compilation.");
		return false;
	}
	FWasmTools Tools;
	if (!Tools.Resolve(SDK, OutError))
	{
		return false;
	}
	FWasmInterface Interface;
	if (!Interface.Read(Sources))
	{
		OutError = TEXT("Missing SDK WASM contract or invalid generated implementation entry.");
		return false;
	}
	const FString Directory = FPaths::ConvertRelativePathToFull(Work / TEXT("Wasm"));
	if (FPaths::DirectoryExists(Directory) || !IFileManager::Get().MakeDirectory(*Directory, true))
	{
		OutError = TEXT("Cannot create a fresh WASM compilation directory: ") + Directory;
		return false;
	}

	const TArray<FString> Common = CompileOptions(Sources, Tools);
	TArray<FString> Link = {TEXT("--no-entry"), TEXT("--export-memory"), TEXT("--gc-sections"),
	                        TEXT("--fatal-warnings"), TEXT("--unresolved-symbols=report-all")};
	for (int32 Index = 0; Index < Sources.Units.Num(); ++Index)
	{
		const FString Unit = FPaths::ConvertRelativePathToFull(Sources.Units[Index]);
		if (!FPaths::FileExists(Unit))
		{
			OutError = TEXT("Missing prepared WASM source: ") + Unit;
			return false;
		}
		const FString Object = Directory / FString::Printf(TEXT("unit-%d.o"), Index);
		TArray<FString> Compile = Common;
		AddLanguageOptions(Compile, Tools, !FPaths::GetExtension(Unit).Equals(TEXT("c"), ESearchCase::IgnoreCase));
		Compile.Append({TEXT("-c"), Unit, TEXT("-o"), Object});
		if (!RunWasmTool(Tools.Compiler, Directory, Compile, TEXT("compile ") + Unit, Deadline, OutError))
		{
			return false;
		}
		Link.Add(Object);
	}

	// The generated unit owns export_name and the explicit initializer. Do
	// not link a command CRT, synthesize an entry or import unresolved symbols.
	Link.Append(Tools.Libraries);
	const FString Module = Directory / TEXT("Main.wasm");
	Link.Append({TEXT("-o"), Module});
	if (!RunWasmTool(Tools.Linker, Directory, Link, TEXT("link ") + Module, Deadline, OutError) ||
	    !CheckLinkedModule(Module, Interface, OutError))
	{
		return false;
	}
	if (FPlatformTime::Seconds() >= Deadline)
	{
		OutError = TEXT("Packaging deadline expired while reading ") + Module;
		return false;
	}
	OutError.Reset();
	OutWasm = Module;
	return true;
}
} // namespace Mod::Editor
