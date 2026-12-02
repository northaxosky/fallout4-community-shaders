<#
.SYNOPSIS
	Formats tracked and untracked C++ and HLSL sources with the pinned clang-format.

.DESCRIPTION
	Installs the pinned clang-format wheel into build/tools on first use and applies the
	repository .clang-format to every non-ignored C, C++ and HLSL source outside extern/.

.PARAMETER Check
	Report unformatted files and fail instead of rewriting them.

.PARAMETER Path
	Limit the run to these source files (repository-relative or absolute); fail on any other.

.PARAMETER Changed
	Limit the run to files changed against origin/main, including the working tree and
	untracked files.
#>
[CmdletBinding()]
param(
	[switch]$Check,
	[string[]]$Path,
	[switch]$Changed
)

$ErrorActionPreference = 'Stop'
$version = '22.1.4'
$root = Split-Path -Parent $PSScriptRoot
$toolDirectory = Join-Path $root "build/tools/clang-format-$version"
$executable = Join-Path $toolDirectory ($IsWindows ? 'clang_format/data/bin/clang-format.exe' : 'clang_format/data/bin/clang-format')

if (-not (Test-Path $executable)) {
	& ($IsWindows ? 'python' : 'python3') -m pip install --quiet --disable-pip-version-check --target $toolDirectory "clang-format==$version"
	if ($LASTEXITCODE -ne 0) { throw "Cannot install clang-format $version" }
}

Push-Location $root
$process = [Diagnostics.Process]::GetCurrentProcess()
$priority = $process.PriorityClass
try {
	# clang-format children inherit the class, so a running game keeps priority.
	if ($IsWindows) { $process.PriorityClass = 'BelowNormal' }
	$selected = @($Path -split ',' | Where-Object { $_ } | ForEach-Object { [IO.Path]::GetRelativePath($root, (Resolve-Path -LiteralPath $_).Path).Replace('\', '/') })
	$files = @(git ls-files --cached --others --exclude-standard '*.h' '*.hpp' '*.c' '*.cpp' '*.hlsl' '*.hlsli' ':!:extern/**' ':!:include/**' | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
	$unmatched = @($selected | Where-Object { $_ -notin $files })
	if ($unmatched) { throw "Not formattable sources:`n$($unmatched -join "`n")" }
	if ($selected) {
		$files = @($files | Where-Object { $_ -in $selected })
	}
	if ($Changed) {
		$changedFiles = @(git diff --name-only (git merge-base origin/main HEAD)) + @(git ls-files --others --exclude-standard)
		$files = @($files | Where-Object { $_ -in $changedFiles })
	}
	$mode = $Check ? @('--dry-run', '--Werror') : @('-i')
	# Heavily preprocessor-branched shaders take minutes each, so run files in parallel.
	$failed = $files | ForEach-Object -ThrottleLimit ([Environment]::ProcessorCount) -Parallel {
		$arguments = $using:mode
		& $using:executable --style=file @arguments $_
		if ($LASTEXITCODE -ne 0) { $_ }
	}
	if ($failed) { throw "Sources are not clang-formatted; run scripts/format.ps1:`n$($failed -join "`n")" }
} finally {
	Pop-Location
	if ($IsWindows) { $process.PriorityClass = $priority }
}
