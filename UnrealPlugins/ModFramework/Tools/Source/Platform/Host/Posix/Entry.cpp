// Copyright (c) 2026 Nelaric Contributors
#include "App/Application.h"

#include <string>
#include <vector>

int main(int Count, char* NativeArgv[])
{
	const std::vector<std::string> Argv{NativeArgv, NativeArgv + Count};
	return Mod::Tools::Application::Run(Argv);
}
