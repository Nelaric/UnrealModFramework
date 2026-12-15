// Copyright (c) 2026 Nelaric Contributors
/** @file CommandDefinition.cpp
 * @brief Lists the operations and their argument contracts.
 */
#include "CommandDefinition.h"

namespace Mod::Tools
{
namespace
{
using namespace Options;

constexpr OptionDefinition ExportScanOptions[] = {Project, MetadataOptions};
constexpr OptionDefinition RequestOptions[] = {Request};
constexpr OptionDefinition HookOptions[] = {Request, HookMode};
constexpr OptionDefinition ProjectHostOptions[] = {Engine, Project, Target, Platform, Configuration, Architecture};
constexpr OptionDefinition DevelopmentHostOptions[] = {Engine, Project, Workspace, SDKPlugin};
constexpr OptionDefinition PrepareMetadataOptions[] = {
    Engine, Project, Target, Platform, Architecture, SourceCommit, EngineCommit, MetadataOutput, MetadataPhase};
constexpr OptionDefinition ReadMetadataOptions[] = {
    Engine, Project, Target, Platform, Configuration, Architecture, SourceCommit, EngineCommit, MetadataBundle};
constexpr OptionDefinition BuildFromMetadataOptions[] = {Engine,         Project,      Target,       Platform,
                                                         Configuration,  Architecture, SourceCommit, EngineCommit,
                                                         MetadataBundle, BuildMode};
constexpr OptionDefinition FileOptions[] = {File};
constexpr OptionDefinition InspectArchiveOptions[] = {File, Platform, Architecture, Anchor};
constexpr OptionDefinition InspectExtensionOptions[] = {File, Platform, Architecture};
constexpr OptionDefinition InspectBinaryOptions[] = {File, Platform, Architecture, BinaryKind};
constexpr OptionDefinition RewriteActionsOptions[] = {Actions};
constexpr OptionDefinition StageSourcesOptions[] = {Project, Target, Platform, Configuration};
constexpr OptionDefinition WatchOptions[] = {Contexts};
constexpr OptionDefinition FinalizeOptions[] = {Contexts, TargetReceipt};
constexpr OptionDefinition EditorEvidenceOptions[] = {Engine, Project, Target, Platform, Configuration};
constexpr OptionDefinition SDKProjectOptions[] = {Project};
constexpr OptionDefinition SDKBuildOptions[] = {Engine, Project};
constexpr OptionDefinition PublishOptions[] = {Bundle,        HostLinkReceipt, AssetRegistry,
                                               StagedProject, Support,         ReleaseOutput};
constexpr OptionDefinition EditorPluginOptions[] = {Package, Dotnet, AutomationTool, EditorModules, Architecture};
constexpr OptionDefinition InspectBundleOptions[] = {Bundle, InspectionOutput};

constexpr auto Internal = CommandVisibility::Internal;

constexpr CommandDefinition HeaderCommands[] = {
    {CommandId::Generate, "generate", "Generate target host sources and SDK artifacts from a UHT request.",
     RequestOptions},
    {CommandId::Scan, "scan", "Scan a .uproject or project directory for export markers and report JSON.",
     ExportScanOptions},
    {CommandId::CheckMetadataOptions, "check-metadata-options",
     "Check a .uproject or project directory's options snapshot. Stale or missing snapshots return status 2.",
     ExportScanOptions},
};

constexpr CommandDefinition SourceCommands[] = {
    {CommandId::AnalyzeHooks, "analyze-hooks",
     "Analyze Hook definitions using their compilation commands and report JSON.", HookOptions},
};

constexpr CommandDefinition BuildCommands[] = {
    {CommandId::BuildProjectHost, "build-project-host", "Build one Unreal project target and verify its host outputs.",
     ProjectHostOptions},
    {CommandId::BuildDevelopmentHost, "build-development-host",
     "Build the native Development Editor and Game in an isolated workspace.", DevelopmentHostOptions},
    {CommandId::PrepareMetadata, "prepare-metadata",
     "Prepare a native Development Editor and export portable metadata.", PrepareMetadataOptions},
    {CommandId::ValidateMetadata, "validate-metadata",
     "Verify a portable Editor metadata bundle for the specified target.", ReadMetadataOptions},
    {CommandId::ImportMetadata, "import-metadata", "Verify and materialize metadata inputs for UHT.",
     ReadMetadataOptions},
    {CommandId::BuildTargetFromMetadata, "build-target-from-metadata",
     "Build a target with a verified metadata bundle and its generated Hook sources.", BuildFromMetadataOptions},
    {CommandId::HashFile, "hash-file", "Print the SHA-256 digest of a file.", FileOptions},
    {CommandId::InspectArchive, "inspect-archive", "Verify a native static archive and its required symbols.",
     InspectArchiveOptions},
    {CommandId::InspectExtension, "inspect-extension", "Verify a native extension image and its required entry point.",
     InspectExtensionOptions},
    {CommandId::InspectBinary, "inspect-binary", "Verify the architecture and kind of a native image.",
     InspectBinaryOptions},
    {CommandId::ProcessNativeMetadata, "process-native-metadata", "Handle a native UBT metadata-generation request.",
     RequestOptions, Internal},
    {CommandId::RewriteCompileActions, "rewrite-compile-actions",
     "Redirect UBT compile actions to generated Hook sources.", RewriteActionsOptions, Internal},
    {CommandId::StageHostSources, "stage-host-sources", "Stage host source copies for a UBT target.",
     StageSourcesOptions, Internal},
    {CommandId::RefreshGenerationWatches, "refresh-generation-watches", "Invalidate stale UBT generation watches.",
     WatchOptions, Internal},
    {CommandId::FinalizeTarget, "finalize-target", "Verify a linked UBT target and write its Mod host link receipt.",
     FinalizeOptions, Internal},
    {CommandId::CaptureEditorInputs, "capture-editor-inputs", "Capture inputs before building the Editor target.",
     EditorEvidenceOptions, Internal},
    {CommandId::RecordEditorBuild, "record-editor-build",
     "Record evidence after successfully building the Editor target.", EditorEvidenceOptions, Internal},
};

constexpr CommandDefinition SDKCommands[] = {
    {CommandId::PlanBundle, "plan-bundle",
     "Validate the project's existing generation artifacts and print the SDK plan.", SDKProjectOptions},
    {CommandId::BuildBundle, "build-bundle",
     "Build a versioned SDK bundle using the project's existing generation artifacts.", SDKProjectOptions},
    {CommandId::BuildDevelopmentSDK, "build-development-sdk",
     "Build a development SDK and verify its Runtime in a Game build.", SDKBuildOptions},
    {CommandId::BuildAuthorSDK, "build-author-sdk",
     "Build a copy-ready authoring SDK from the project's export contracts.", SDKBuildOptions},
    {CommandId::PublishGameRelease, "publish-game-release", "Publish the SDK for a staged and verified Game release.",
     PublishOptions},
    {CommandId::BuildEditorPlugin, "build-editor-plugin", "Build the SDK development plugin for an installed Editor.",
     EditorPluginOptions},
    {CommandId::InspectBundle, "inspect-bundle", "Verify an SDK bundle and report its capabilities as JSON.",
     InspectBundleOptions},
};

constexpr GroupDefinition Groups[] = {
    {CommandGroup::Header, "header", "Scan export declarations and generate target artifacts.", HeaderCommands},
    {CommandGroup::Source, "source", "Analyze and rewrite Hook sources.", SourceCommands},
    {CommandGroup::Build, "build", "Build Unreal targets, transfer metadata, and inspect native artifacts.",
     BuildCommands},
    {CommandGroup::SDK, "sdk", "Build, publish, and inspect game-specific SDKs.", SDKCommands},
};
} // namespace

std::span<const GroupDefinition> CommandGroups()
{
	return Groups;
}
} // namespace Mod::Tools
