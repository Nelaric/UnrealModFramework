// Copyright (c) 2026 Nelaric Contributors
#include "App/Application.h"

int main(int Count, char* Arguments[])
{
	return Mod::Tools::Application::Run({Arguments, Arguments + Count});
}
