# Copyright (c) 2026 Nelaric Contributors
param([Parameter(Mandatory)][string]$ToolsDirectory)

$ErrorActionPreference = 'Stop'
$ActiveLinks = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)

function Resolve-Directory([string]$Path) {
    $directory = [System.IO.DirectoryInfo]::new($Path)
    if ($null -eq $directory.Parent) {
        return $directory.FullName
    }

    # Resolve the parent first so relative link targets use the physical parent.
    $parent = Resolve-Directory $directory.Parent.FullName
    $item = Get-Item -LiteralPath ([System.IO.Path]::Combine($parent, $directory.Name)) -Force
    if ($item.LinkType -notin @('Junction', 'SymbolicLink')) {
        return $item.FullName
    }

    if (-not $ActiveLinks.Add($item.FullName)) {
        throw "Circular directory link: $($item.FullName)"
    }
    try {
        $target = [string]$item.Target
        return Resolve-Directory ([System.IO.Path]::Combine($parent, $target))
    } finally {
        [void]$ActiveLinks.Remove($item.FullName)
    }
}

$build = Join-Path (Resolve-Directory $ToolsDirectory) 'Build.bat'
# The caller's parsed options and compiler environment survive the handoff.
$env:UMF_BUILD_FROM_RESOLVED_DIRECTORY = '1'
& $build
exit $LASTEXITCODE
