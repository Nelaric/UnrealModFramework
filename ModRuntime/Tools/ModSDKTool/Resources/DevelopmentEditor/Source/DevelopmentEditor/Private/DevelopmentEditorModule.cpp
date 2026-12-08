// Copyright (c) 2026 Nelaric Contributors
#include "ModPackageEditor.h"
#include "Modules/ModuleManager.h"
#include "Packaging/ModSdkPackageData.h"

#if !UMF_AUTHOR_RELEASE
#include "ModSDKBuildEditor.h"
#endif

namespace Mod::Editor
{
class FDevelopmentEditorModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
#if !UMF_AUTHOR_RELEASE
		BuildEditor = MakeUnique<FModSDKBuildEditor>();
		BuildEditor->Startup();
#endif
		PackageEditor = MakeUnique<FModPackageEditor>();
		PackageEditor->Startup();
	}

	void ShutdownModule() override
	{
		PackageEditor.Reset();
#if !UMF_AUTHOR_RELEASE
		BuildEditor.Reset();
#endif
	}

private:
#if !UMF_AUTHOR_RELEASE
	TUniquePtr<FModSDKBuildEditor> BuildEditor;
#endif
	TUniquePtr<FModPackageEditor> PackageEditor;
};
} // namespace Mod::Editor

IMPLEMENT_MODULE(Mod::Editor::FDevelopmentEditorModule, DevelopmentEditor);
