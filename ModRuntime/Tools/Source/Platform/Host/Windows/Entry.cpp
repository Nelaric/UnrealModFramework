// Copyright (c) 2026 Nelaric Contributors
#include "App/Application.h"
#include "Host/Files/Path.h"

#include <filesystem>
#include <string>
#include <vector>

int wmain(int Count, wchar_t* NativeArgv[])
{
	std::vector<std::string> Utf8Argv;
	Utf8Argv.reserve(Count);
	for (int Index = 0; Index < Count; ++Index)
	{
		const std::filesystem::path NativeArgument(NativeArgv[Index]);
		Utf8Argv.push_back(Mod::BuildTool::Path::PathToUtf8(NativeArgument));
	}
	return Mod::Tools::Application::Run(Utf8Argv);
}
