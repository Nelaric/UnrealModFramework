// Copyright (c) 2026 Nelaric Contributors
#include "App/Application.h"
#include "Host/Files/Path.h"

#include <filesystem>
#include <string>
#include <vector>

int wmain(int Count, wchar_t* Arguments[])
{
	std::vector<std::string> Utf8;
	Utf8.reserve(Count);
	for (int Index = 0; Index < Count; ++Index)
	{
		Utf8.push_back(Mod::BuildTool::Path::PathToUtf8(std::filesystem::path(Arguments[Index])));
	}
	return Mod::Tools::Application::Run(Utf8);
}
