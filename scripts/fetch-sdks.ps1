<#
.SYNOPSIS
	Verifies and stages the SDK runtime DLLs that are not vendored in this repository.

.DESCRIPTION
	Reads scripts/sdk-manifest.psd1, downloads each archive, verifies its SHA-256 against the
	manifest pin or, for Repository packages, the SHA256SUMS.txt of the release built from the
	pinned Submodule commit, and stages the required files into their manifest destinations,
	removing files the package no longer lists. Each staged package gets a .sdk-stamp.json, naming
	the commit for Repository packages, which the build checks. Re-running is cheap: an archive whose digest
	already matches the cached copy is not downloaded again. Archives are downloaded to a unique temp
	file and renamed into place only after the digest verifies, and extraction uses a unique temp
	directory, so concurrent runs can share one cache.

.PARAMETER CacheDirectory
	Where downloaded archives are kept. Defaults to %LOCALAPPDATA%\FO4CommunityShaders\sdk-cache,
	shared across checkouts because every archive is digest-verified.

.PARAMETER Force
	Re-download archives even when a verified cached copy exists.

.PARAMETER PackageName
	Stage only the named manifest packages. Defaults to all packages.
#>
[CmdletBinding()]
param(
	[string]$CacheDirectory,
	[switch]$Force,
	[string[]]$PackageName
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
$manifestPath = Join-Path $PSScriptRoot 'sdk-manifest.psd1'
if (-not (Test-Path -LiteralPath $manifestPath)) {
	throw "SDK manifest not found at $manifestPath"
}

if (-not $CacheDirectory) {
	$CacheDirectory = Join-Path $env:LOCALAPPDATA 'FO4CommunityShaders\sdk-cache'
}
New-Item -ItemType Directory -Force -Path $CacheDirectory | Out-Null

$manifest = Import-PowerShellDataFile -LiteralPath $manifestPath
$packages = @($manifest.Packages)
if ($PackageName) {
	foreach ($name in $PackageName) {
		if ($name -notin $packages.Name) {
			throw "Unknown SDK package '$name'. Available packages: $($packages.Name -join ', ')."
		}
	}
	$packages = @($packages | Where-Object { $_.Name -in $PackageName })
}

function Test-Digest {
	param([string]$Path, [string]$Expected)
	if (-not (Test-Path -LiteralPath $Path)) { return $false }
	$actual = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
	return $actual -ieq $Expected
}

function Get-Archive {
	param([hashtable]$Package)

	if ($Package.ContainsKey('Repository')) {
		$Package.Commit = Get-SubmoduleCommit -Package $Package
		Resolve-SubmoduleRelease -Package $Package
	}
	if (-not $Package.Url -or -not $Package.Sha256) {
		throw "[$($Package.Name)] has no archive URL and SHA-256 pin."
	}
	$extension = [IO.Path]::GetExtension(([uri]$Package.Url).AbsolutePath)
	if ($extension -ne '.cab') { $extension = '.zip' }
	$archivePath = Join-Path $CacheDirectory ("{0}-{1}{2}" -f $Package.Name, $Package.Version, $extension)

	if (-not $Force -and (Test-Digest -Path $archivePath -Expected $Package.Sha256)) {
		Write-Host "[$($Package.Name)] cached archive digest matches; skipping download."
		return $archivePath
	}

	Write-Host "[$($Package.Name)] downloading $($Package.Url)"
	$partialPath = "$archivePath.$([guid]::NewGuid().ToString('N')).tmp"
	try {
		Invoke-WebRequest -Uri $Package.Url -OutFile $partialPath -UseBasicParsing

		if (-not (Test-Digest -Path $partialPath -Expected $Package.Sha256)) {
			$actual = (Get-FileHash -LiteralPath $partialPath -Algorithm SHA256).Hash
			throw "[$($Package.Name)] SHA-256 mismatch. expected=$($Package.Sha256) actual=$actual"
		}
		Move-Item -LiteralPath $partialPath -Destination $archivePath -Force
	} finally {
		Remove-Item -LiteralPath $partialPath -Force -ErrorAction SilentlyContinue
	}

	Write-Host "[$($Package.Name)] digest verified."
	return $archivePath
}

function Get-SubmoduleCommit {
	param([hashtable]$Package)

	$commit = (& git -C (Join-Path $repoRoot $Package.Submodule) rev-parse HEAD 2>$null)
	if ($LASTEXITCODE -ne 0 -or -not $commit) {
		throw "[$($Package.Name)] $($Package.Submodule) is not initialized; run scripts\fetch-submodules.ps1."
	}
	return $commit.Trim()
}

function Resolve-SubmoduleRelease {
	param([hashtable]$Package)

	$headers = @{ Accept = 'application/vnd.github+json' }
	$token = if ($env:GH_TOKEN) { $env:GH_TOKEN } else { $env:GITHUB_TOKEN }
	if ($token) { $headers.Authorization = "Bearer $token" }
	# The fork tags each release <version>-<short SHA of the commit it built>.
	$short = $Package.Commit.Substring(0, 7)
	$releases = Invoke-RestMethod -Headers $headers `
		-Uri "https://api.github.com/repos/$($Package.Repository)/releases?per_page=100"
	$release = $releases | Where-Object { $_.tag_name -like "*-$short" } | Select-Object -First 1
	if (-not $release) {
		throw "[$($Package.Name)] $($Package.Repository) has no release tagged for $($Package.Submodule) commit $short."
	}
	$base = "https://github.com/$($Package.Repository)/releases/download/$($release.tag_name)"
	$sums = (Invoke-WebRequest -UseBasicParsing -Uri "$base/SHA256SUMS.txt").Content
	if ($sums -is [byte[]]) { $sums = [Text.Encoding]::UTF8.GetString($sums) }
	$line = $sums -split "`r?`n" | Where-Object { $_ -match "^([0-9a-fA-F]{64})\s+$([regex]::Escape($Package.Asset))$" } |
		Select-Object -First 1
	if (-not $line) {
		throw "[$($Package.Name)] $($release.tag_name) SHA256SUMS.txt has no entry for $($Package.Asset)."
	}
	$Package.Version = $release.tag_name
	$Package.Url = "$base/$($Package.Asset)"
	$Package.Sha256 = ($line -split '\s+')[0]
	Write-Host "[$($Package.Name)] release $($Package.Version) for $($Package.Submodule) $short"
}
function Copy-StagedFile {
	param([string]$ExtractRoot, [string]$FileName, [string]$Destination, [bool]$Required)

	# Entries are archive-relative paths: SDK archives ship the same file name in several
	# places, including watermarked development builds under bin/x64/development.
	$leaf = Split-Path -Path $FileName -Leaf
	$relative = ($FileName -replace '/', '\')
	$rootPrefix = (Resolve-Path -LiteralPath $ExtractRoot).Path.TrimEnd('\') + '\'

	$found = @(Get-ChildItem -LiteralPath $ExtractRoot -Recurse -File -Filter $leaf |
		Where-Object {
			$_.FullName.Substring($rootPrefix.Length).Equals($relative, [System.StringComparison]::OrdinalIgnoreCase)
		})

	if ($found.Count -eq 0) {
		if ($Required) {
			throw "Required file '$FileName' was not found in the archive."
		}
		Write-Warning "Optional file '$FileName' was not found in the archive."
		return
	}

	Copy-Item -LiteralPath $found[0].FullName -Destination (Join-Path $Destination $leaf) -Force
	Write-Host "  staged $leaf"
}

$expandExe = Join-Path $env:SystemRoot 'System32\expand.exe' # Git's expand shadows it
$runRoot = Join-Path ([IO.Path]::GetTempPath()) "sdk-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
try {
	foreach ($package in $packages) {
		$archivePath = Get-Archive -Package $package
		$extractRoot = Join-Path $runRoot ("{0}-{1}" -f $package.Name, $package.Version)
		$destination = Join-Path $repoRoot $package.Destination
		New-Item -ItemType Directory -Force -Path $destination | Out-Null
		# A partial restage must not keep the previous release's stamp.
		$stamp = Join-Path $destination '.sdk-stamp.json'
		Remove-Item -LiteralPath $stamp -Force -ErrorAction SilentlyContinue

		if ($package.ContainsKey('Members')) {
			New-Item -ItemType Directory -Force -Path $extractRoot | Out-Null
			foreach ($member in $package.Members.GetEnumerator()) {
				& $expandExe $archivePath "-F:$($member.Key)" $extractRoot | Out-Null
				$extracted = Join-Path $extractRoot $member.Key
				if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $extracted)) {
					throw "[$($package.Name)] cabinet member '$($member.Key)' was not extracted."
				}
				Copy-Item -LiteralPath $extracted -Destination (Join-Path $destination $member.Value) -Force
				Write-Host "  staged $($member.Value)"
			}
			$owned = @($package.Members.Values)
		} else {
			Expand-Archive -LiteralPath $archivePath -DestinationPath $extractRoot -Force

			foreach ($file in $package.Files) {
				Copy-StagedFile -ExtractRoot $extractRoot -FileName $file -Destination $destination -Required $true
			}
			foreach ($license in $package.Licenses) {
				Copy-StagedFile -ExtractRoot $extractRoot -FileName $license -Destination $destination -Required $true
			}
			$owned = @($package.Files) + @($package.Licenses) | ForEach-Object { Split-Path -Path $_ -Leaf }
		}

		# Destinations install by glob, so files a release dropped must not linger.
		Get-ChildItem -LiteralPath $destination -File | Where-Object { $_.Name -notin $owned } | ForEach-Object {
			Remove-Item -LiteralPath $_.FullName -Force
			Write-Host "  removed stale $($_.Name)"
		}
		# xmake needs it, with its commit matching the submodule's.
		$stampData = [ordered]@{ package = $package.Name; release = $package.Version }
		if ($package.ContainsKey('Commit')) { $stampData.commit = $package.Commit }
		$stampData | ConvertTo-Json | Set-Content -LiteralPath $stamp -Encoding utf8NoBOM

		Remove-Item -LiteralPath $extractRoot -Recurse -Force
		Write-Host "[$($package.Name)] staged into $($package.Destination)"
	}
} finally {
	Remove-Item -LiteralPath $runRoot -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host 'SDK staging complete.'
