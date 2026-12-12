// Copyright (c) 2026 Nelaric Contributors
/** @file CommandDefinition.h
 * @brief Declares the ModTool command and option contracts shared by parsing and help.

 */
#pragma once

#include <iosfwd>
#include <span>
#include <string_view>

/// Defines ModTool's command-line interface independently of business dispatch.
namespace Mod::Tools
{
/// Selects the business group to dispatch.
enum class CommandGroup
{
	Header,
	Source,
	Build,
	SDK,
};

/// Identifies a business operation independently of its command-line spelling.
enum class CommandId
{
	Generate,
	Scan,
	CheckMetadataOptions,
	AnalyzeHooks,
	BuildProjectHost,
	BuildDevelopmentHost,
	PrepareMetadata,
	ValidateMetadata,
	ImportMetadata,
	BuildTargetFromMetadata,
	HashFile,
	InspectArchive,
	InspectExtension,
	InspectBinary,
	ProcessNativeMetadata,
	RewriteCompileActions,
	StageHostSources,
	RefreshGenerationWatches,
	FinalizeTarget,
	CaptureEditorInputs,
	RecordEditorBuild,
	PlanBundle,
	BuildBundle,
	BuildDevelopmentSDK,
	BuildAuthorSDK,
	PublishGameRelease,
	BuildEditorPlugin,
	InspectBundle,
};

/// Controls listing in group help. Both kinds can be invoked and have command help.
enum class CommandVisibility
{
	Public,
	Internal,
};

/// Specifies the syntax and representation of an option value.
enum class OptionType
{
	Text,
	Path,
	Identifier,
	Commit,
	Enumeration,
};

/// Defines a named argument. All views in a definition refer to static storage.
struct OptionDefinition
{
	/// Complete option spelling, including the leading double hyphen.
	std::string_view Name;
	/// User-facing description of the argument.
	std::string_view Description;
	/// Value type used for validation and help.
	OptionType Type;
	/// Whether the invocation must supply this option explicitly.
	bool bRequired = true;
	/// Whether the same option can supply multiple values in order.
	bool bRepeatable = false;
	/// Case-sensitive values when Type is Enumeration.
	std::span<const std::string_view> Choices{};
	/// Value used when an optional option is omitted. Empty means no value.
	std::string_view DefaultValue{};
};

/// Supplies the name, help and options of one operation.
struct CommandDefinition
{
	/// Operation selected by this definition.
	CommandId Id;
	/// Command token following the group.
	std::string_view Name;
	/// Short description used in command and group help.
	std::string_view Description;
	/// Ordered option list for validation and usage.
	std::span<const OptionDefinition> Options;
	/// Whether to list the operation in group help.
	CommandVisibility Visibility = CommandVisibility::Public;
};

/// Supplies the selector, purpose and commands of one business group.
struct GroupDefinition
{
	/// Application dispatch selector.
	CommandGroup Id;
	/// Group token following ModTool.
	std::string_view Name;
	/// Purpose shown in application help.
	std::string_view Description;
	/// Operations available in the group.
	std::span<const CommandDefinition> Commands;
};

/// Identifies the argument-free options recognized by the application.
enum class GlobalAction
{
	Help,
	Version,
};

/// Describes a global switch and where it is available.
struct GlobalOption
{
	/// Behavior selected by the switch.
	GlobalAction Action;
	/// Complete switch spelling.
	std::string_view Name;
	/// Description displayed in help.
	std::string_view Description;
	/// Whether this switch is reserved for application scope.
	bool bApplicationOnly;
};

/// All global switches are complete invocations at their allowed scope.
inline constexpr GlobalOption GlobalOptions[] = {
    {GlobalAction::Help, "--help", "Show help for the current scope.", false},
    {GlobalAction::Version, "--version", "Print the ModTool version.", true},
};

/// Canonical option definitions used by command declarations and by their consumers.
namespace Options
{
/// Build configurations accepted by Unreal Build Tool.
inline constexpr std::string_view Configurations[] = {"Debug", "DebugGame", "Development", "Shipping", "Test"};
/// Hook analysis can provide a rewrite or a validation report.
inline constexpr std::string_view HookModes[] = {"rewrite", "validate"};
/// Metadata preparation can run both phases or a selected phase.
inline constexpr std::string_view MetadataPhases[] = {"all", "bootstrap", "export"};
/// A target can reuse current outputs or be rebuilt.
inline constexpr std::string_view BuildModes[] = {"normal", "rebuild"};
/// Native image kinds the binary inspector can distinguish.
inline constexpr std::string_view BinaryKinds[] = {"executable", "dynamic-library"};

/// Unreal project path.
inline constexpr OptionDefinition Project{"--project", "Unreal project path.", OptionType::Path};
/// Unreal Engine installation or Engine directory.
inline constexpr OptionDefinition Engine{"--engine", "Unreal Engine installation or Engine directory.",
                                         OptionType::Path};
/// Unreal Build Tool target name.
inline constexpr OptionDefinition Target{"--target", "Unreal Build Tool target name.", OptionType::Identifier};
/// Unreal Build Tool platform name.
inline constexpr OptionDefinition Platform{"--platform", "Unreal Build Tool platform name.", OptionType::Identifier};
/// Unreal Build Tool configuration.
inline constexpr OptionDefinition Configuration{.Name = "--configuration",
                                                .Description = "Unreal Build Tool configuration.",
                                                .Type = OptionType::Enumeration,
                                                .Choices = Configurations};
/// Native target architecture.
inline constexpr OptionDefinition Architecture{
    "--architecture", "Native target architecture identifier, such as x64 or arm64.", OptionType::Identifier};
/// Project revision used to verify a portable metadata bundle.
inline constexpr OptionDefinition SourceCommit{"--source-commit", "Project source revision.", OptionType::Commit};
/// Engine revision used to verify a portable metadata bundle.
inline constexpr OptionDefinition EngineCommit{"--engine-commit", "Unreal Engine source revision.", OptionType::Commit};
/// Metadata bundle consumed by a build or validation operation.
inline constexpr OptionDefinition MetadataBundle{"--metadata-bundle", "Portable Editor metadata bundle directory.",
                                                 OptionType::Path};
/// Input JSON request for the selected operation.
inline constexpr OptionDefinition Request{"--request", "JSON request file for this operation.", OptionType::Path};
/// Export metadata option catalog supplying the project's supported choices.
inline constexpr OptionDefinition MetadataOptions{"--metadata-options", "Export metadata options snapshot (JSON).",
                                                  OptionType::Path};
/// Determines whether to return rewrites or validation results.
inline constexpr OptionDefinition HookMode{.Name = "--hook-mode",
                                           .Description = "Return rewritten sources or validate the Hook definitions.",
                                           .Type = OptionType::Enumeration,
                                           .bRequired = false,
                                           .Choices = HookModes,
                                           .DefaultValue = "rewrite"};
/// Location for the isolated copy of the host project.
inline constexpr OptionDefinition Workspace{"--workspace", "Isolated host workspace directory.", OptionType::Path};
/// SDK plugin to install and verify in the isolated Game target.
inline constexpr OptionDefinition SDKPlugin{.Name = "--sdk-plugin",
                                            .Description =
                                                "Generated .uplugin to install and verify in the Game target.",
                                            .Type = OptionType::Path,
                                            .bRequired = false};
/// Selects the phases used to prepare a portable bundle.
inline constexpr OptionDefinition MetadataPhase{.Name = "--phase",
                                                .Description = "Build the Editor, export from it, or run both phases.",
                                                .Type = OptionType::Enumeration,
                                                .bRequired = false,
                                                .Choices = MetadataPhases,
                                                .DefaultValue = "all"};
/// Destination of a prepared metadata bundle.
inline constexpr OptionDefinition MetadataOutput{"--output", "Metadata bundle directory to write.", OptionType::Path};
/// Controls rebuild of a target compiled with portable metadata.
inline constexpr OptionDefinition BuildMode{.Name = "--build-mode",
                                            .Description = "Reuse current build outputs or rebuild the target.",
                                            .Type = OptionType::Enumeration,
                                            .bRequired = false,
                                            .Choices = BuildModes,
                                            .DefaultValue = "normal"};
/// File to read for hashing or native artifact inspection.
inline constexpr OptionDefinition File{"--file", "Input file.", OptionType::Path};
/// Each required symbol in an archive's index.
inline constexpr OptionDefinition Anchor{.Name = "--anchor",
                                         .Description = "Symbol that the archive must define. Supply one per symbol.",
                                         .Type = OptionType::Text,
                                         .bRepeatable = true};
/// Kind of native image to inspect.
inline constexpr OptionDefinition BinaryKind{.Name = "--kind",
                                             .Description = "Expected native image kind.",
                                             .Type = OptionType::Enumeration,
                                             .Choices = BinaryKinds};
/// UBT compile-action document to update in place.
inline constexpr OptionDefinition Actions{"--actions", "UBT compile-action JSON file to update.", OptionType::Path};
/// Generation watch document with the target's host contexts.
inline constexpr OptionDefinition Contexts{"--contexts", "Target generation watch document (watch.json).",
                                           OptionType::Path};
/// UBT receipt for a linked target.
inline constexpr OptionDefinition TargetReceipt{"--target-receipt", "Linked Unreal target receipt (.target file).",
                                                OptionType::Path};
/// Input SDK bundle.
inline constexpr OptionDefinition Bundle{"--bundle", "Built SDK bundle directory.", OptionType::Path};
/// Verified Game link receipt for release publication.
inline constexpr OptionDefinition HostLinkReceipt{"--host-link-receipt", "Verified Game host link receipt (JSON).",
                                                  OptionType::Path};
/// Cooked asset registry used to publish the Game release.
inline constexpr OptionDefinition AssetRegistry{"--asset-registry", "Cooked asset registry (AssetRegistry.bin).",
                                                OptionType::Path};
/// Staged project tree containing the cooked Game.
inline constexpr OptionDefinition StagedProject{"--staged-project", "Staged Game project directory.", OptionType::Path};
/// Game release support settings.
inline constexpr OptionDefinition Support{"--support", "Game release support configuration (JSON).", OptionType::Path};
/// Destination of the published SDK.
inline constexpr OptionDefinition ReleaseOutput{"--output", "SDK release directory to publish.", OptionType::Path};
/// Root of the SDK package receiving the development plugin.
inline constexpr OptionDefinition Package{"--package", "SDK package directory receiving the plugin.", OptionType::Path};
/// .NET host executable used to run AutomationTool.
inline constexpr OptionDefinition Dotnet{"--dotnet", ".NET host executable.", OptionType::Path};
/// Unreal AutomationTool entry assembly.
inline constexpr OptionDefinition AutomationTool{"--automation-tool", "Unreal AutomationTool.dll assembly.",
                                                 OptionType::Path};
/// Installed Editor module manifest carrying the build ID.
inline constexpr OptionDefinition EditorModules{"--editor-modules", "Installed UnrealEditor.modules file.",
                                                OptionType::Path};
/// Optional JSON inspection result destination.
inline constexpr OptionDefinition InspectionOutput{.Name = "--output",
                                                   .Description =
                                                       "Write the JSON result to this file. Defaults to stdout.",
                                                   .Type = OptionType::Path,
                                                   .bRequired = false};
} // namespace Options

/** @brief Returns the group definitions in help order.
 * @return A view valid for the lifetime of the application.
 */
std::span<const GroupDefinition> CommandGroups();

/** @brief Writes application, group or command help using the definitions.
 * @param Output Stream receiving the usage
 * and descriptions.
 * @param Group Selected group, or null for application help.
 * @param Command Command in Group,
 * or null for application or group help.
 */
void WriteCommandHelp(std::ostream& Output, const GroupDefinition* Group, const CommandDefinition* Command);
} // namespace Mod::Tools
