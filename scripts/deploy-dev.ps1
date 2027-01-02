<#
.SYNOPSIS
	Builds the plugin and deploys it into an MO2 mod folder with a chosen settings TOML.

.DESCRIPTION
	Clears the deploy environment variables, refuses to run while the game is open, builds releasedbg,
	installs into build/isolated-install, mirrors that into the mod folder (keeping its ShaderCache,
	Presets and plugin TOML), then overwrites the plugin TOML and verifies the DLL and PDB hashes.
	Every feature the TOML leaves without a load key is loaded, RenderDoc included unless -NoRenderDoc.
	Path Tracing and Global Illumination stay off unless -PathTracing or -GlobalIllumination.
	The shader cache may grow to 16 GiB unless the TOML sets max_size_mb.
	Use -WhatIf to list the steps without building or copying.

.PARAMETER Mod
	MO2 mod folder path, or a folder name under -ModsRoot.

.PARAMETER Toml
	Settings TOML to deploy, typically written for the feature under test.

.PARAMETER Preset
	Base preset from scripts/dev-presets (taa-all, dlss-all) used when -Toml is not given.

.PARAMETER ModsRoot
	Folder holding named mods. Defaults to XSE_FO4_MODS_PATH.

.PARAMETER NoRenderDoc
	Turn RenderDoc off for performance measurements; its API hooks skew timings.

.PARAMETER PathTracing
	Load Path Tracing. Without it the feature stays off, whatever the TOML says.

.PARAMETER GlobalIllumination
	Load Global Illumination. Without it the feature stays off, whatever the TOML says.

.PARAMETER ShadersOnly
	Copy only changed shader files, also while the game runs. The DLL, TOML and shader cache stay.
	Switch on Advanced > Reload shaders on save in the game first.
#>
[CmdletBinding(SupportsShouldProcess)]
param(
	[Parameter(Mandatory)][string]$Mod,
	[string]$Toml,
	[string]$Preset = 'taa-all',
	[string]$ModsRoot = $env:XSE_FO4_MODS_PATH,
	[switch]$NoRenderDoc,
	[switch]$PathTracing,
	[switch]$GlobalIllumination,
	[switch]$ShadersOnly
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$plugin = 'F4SE\Plugins\FO4CommunityShaders'
$install = Join-Path $root 'build\isolated-install'

function Add-TomlKey([string]$Settings, [string]$Section, [string]$Line) {
	$header = "(?m)^\[$([regex]::Escape($Section))\][ \t]*\r?$"
	if ($Settings -match $header) { return $Settings -replace $header, "[$Section]`n$Line" }
	return $Settings.TrimEnd() + "`n`n[$Section]`n$Line`n"
}

if (-not $Toml) { $Toml = Join-Path $PSScriptRoot "dev-presets\$Preset.toml" }
if (-not (Test-Path -LiteralPath $Toml -PathType Leaf)) { throw "Settings TOML not found: $Toml" }
$modPath = (Test-Path -LiteralPath $Mod -PathType Container) ? (Resolve-Path -LiteralPath $Mod).Path : ($ModsRoot ? (Join-Path $ModsRoot $Mod) : $Mod)
if (-not (Test-Path -LiteralPath $modPath -PathType Container)) { throw "Mod folder not found: $modPath" }

if ($ShadersOnly) {
	$shaders = Join-Path $modPath 'Shaders'
	if (-not (Test-Path -LiteralPath $shaders -PathType Container)) { throw "No deployed shaders in $modPath. Run a full deploy first." }
	if ($PSCmdlet.ShouldProcess($shaders, 'stage and copy changed shader files')) {
		& xmake build -P $root -y ShaderStage
		if ($LASTEXITCODE -ne 0) { throw "xmake build ShaderStage failed (exit $LASTEXITCODE)." }
		robocopy (Join-Path $root 'build\ShaderStage\Shaders') $shaders *.hlsl *.hlsli /E /NJH /NJS /NP /NDL
		if ($LASTEXITCODE -ge 8) { throw "robocopy failed (exit $LASTEXITCODE)." }
		$global:LASTEXITCODE = 0
		"Deployed changed shaders -> $shaders"
	}
	return
}

if (Get-Process Fallout4, f4se_loader -ErrorAction SilentlyContinue) { throw 'Close Fallout 4 before deploying.' }

if ($PSCmdlet.ShouldProcess($modPath, "build, install and deploy with $Toml")) {
	if (Test-Path -LiteralPath $install) { Remove-Item -LiteralPath $install -Recurse -Force }
	# xmake auto-installs when these are set; the caller's session keeps its values.
	$deployVars = 'XSE_FO4_MODS_PATH', 'XSE_FO4_GAME_PATH'
	$saved = @{}
	foreach ($name in $deployVars) { $saved[$name] = [Environment]::GetEnvironmentVariable($name) }
	try {
		foreach ($name in $deployVars) { [Environment]::SetEnvironmentVariable($name, $null) }
		foreach ($step in @(@('f', '-P', $root, '-m', 'releasedbg', '-y'), @('build', '-P', $root, '-y', 'FO4CommunityShaders'), @('install', '-P', $root, '-o', $install, 'FO4CommunityShaders'))) {
			& xmake @step
			if ($LASTEXITCODE -ne 0) { throw "xmake $($step -join ' ') failed (exit $LASTEXITCODE)." }
		}
	} finally {
		foreach ($name in $deployVars) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
	}
	robocopy $install $modPath /MIR /NJH /NJS /NP /NDL /XF FO4CommunityShaders.toml meta.ini /XD ShaderCache Presets | Out-Null
	if ($LASTEXITCODE -ge 8) { throw "robocopy failed (exit $LASTEXITCODE)." }
	New-Item -ItemType Directory -Force (Join-Path $modPath $plugin) | Out-Null
	$settings = Get-Content -LiteralPath $Toml -Raw
	# Unpinned features get an explicit load key, so derive the list from the sources.
	$features = Get-ChildItem (Join-Path $root 'features\*\src\*.h') |
		Select-String -Pattern 'GetName\(\) const override \{ return "(\w+)"; \}' |
		ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique
	if (-not $features) { throw 'No feature names found under features\.' }
	# Raytracing replaces the lighting under test.
	$pins = @{ RemoteControl = $true; CSEditor = $true; RenderDoc = -not $NoRenderDoc.IsPresent; PathTracing = $PathTracing.IsPresent; GlobalIllumination = $GlobalIllumination.IsPresent }
	foreach ($feature in $features) {
		$pinned = $pins.ContainsKey($feature)
		$load = "load = $(($pinned ? $pins[$feature] : $true).ToString().ToLower())"
		$section = "(?ms)^\[features\.$feature\][ \t]*\r?\n(?:(?!^\[).)*?^[ \t]*#?[ \t]*load[ \t]*=[ \t]*\w+[^\r\n]*"
		$explicit = "(?ms)^\[features\.$feature\][ \t]*\r?\n(?:(?!^\[).)*?^[ \t]*load[ \t]*="
		if (-not $pinned -and $settings -match $explicit) { continue }
		if ($settings -match $section) {
			$settings = [regex]::Replace($settings, $section, { param($m) $m.Value -replace '[ \t]*#?[ \t]*load[ \t]*=[ \t]*\w+[^\r\n]*$', $load }, 1)
		} else {
			$settings = Add-TomlKey $settings "features.$feature" $load
		}
	}
	# Branch builds fill the player default with variants and evict each other.
	if ($settings -notmatch '(?ms)^\[shader_cache\][ \t]*\r?\n(?:(?!^\[).)*?^[ \t]*max_size_mb[ \t]*=') {
		$settings = Add-TomlKey $settings 'shader_cache' 'max_size_mb = 16384'
	}
	Set-Content -LiteralPath (Join-Path $modPath "$plugin\FO4CommunityShaders.toml") -Value $settings -NoNewline

	foreach ($name in 'FO4CommunityShaders.dll', 'FO4CommunityShaders.pdb') {
		$built = (Get-FileHash (Join-Path $install "F4SE\Plugins\$name") -Algorithm SHA256).Hash
		$deployed = (Get-FileHash (Join-Path $modPath "F4SE\Plugins\$name") -Algorithm SHA256).Hash
		if ($built -ne $deployed) { throw "$name hash mismatch after deploy." }
		if ($name.EndsWith('.dll')) { $dll = $deployed }
	}
	$dirty = git -C $root status --porcelain --untracked-files=no
	"Deployed $(git -C $root rev-parse --short HEAD)$($dirty ? '+dirty' : '') DLL SHA-256 $dll -> $modPath"
}
