param(
    [Parameter(Mandatory = $true)][string]$StageDir,
    [Parameter(Mandatory = $true)][string]$OutputMsi,
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$WxsTemplate,
    [string]$WixExe = "wix.exe"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$resolvedStage = (Resolve-Path $StageDir).Path
$resolvedTemplate = (Resolve-Path $WxsTemplate).Path
$outputFull = [System.IO.Path]::GetFullPath($OutputMsi)
$outputParent = Split-Path -Parent $outputFull
if ($outputParent -and -not (Test-Path $outputParent)) {
    New-Item -ItemType Directory -Force -Path $outputParent | Out-Null
}

function Get-StableId([string]$Prefix, [string]$Seed) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $bytes = [System.Text.Encoding]::UTF8.GetBytes($Seed.ToLowerInvariant())
        $hash = ($sha.ComputeHash($bytes) | ForEach-Object { $_.ToString("x2") }) -join ""
        return "${Prefix}_$($hash.Substring(0, 16))"
    } finally {
        $sha.Dispose()
    }
}

function Escape-Xml([string]$Value) {
    return [System.Security.SecurityElement]::Escape($Value)
}

$dirIds = @{ "" = "INSTALLFOLDER" }
$dirTreeXml = New-Object System.Text.StringBuilder
$compXml = New-Object System.Text.StringBuilder

function Write-DirChildren([string]$RelDir, [string]$Indent) {
    $absDir = if ($RelDir -eq "") { $resolvedStage } else { Join-Path $resolvedStage $RelDir }
    $subDirs = @(Get-ChildItem -LiteralPath $absDir -Directory | Sort-Object Name)
    foreach ($d in $subDirs) {
        $childFiles = @(Get-ChildItem -LiteralPath $d.FullName -File -Recurse)
        if ($childFiles.Count -eq 0) { continue }
        $childRel = if ($RelDir -eq "") { $d.Name } else { "$RelDir/$($d.Name)" }
        $dId = Get-StableId "dir" $childRel
        $dirIds[$childRel] = $dId
        $escapedName = Escape-Xml $d.Name
        [void]$dirTreeXml.AppendLine("${Indent}<Directory Id=""$dId"" Name=""$escapedName"">")
        Write-DirChildren $childRel "$Indent  "
        [void]$dirTreeXml.AppendLine("${Indent}</Directory>")
    }
}

Write-DirChildren "" "      "

$allFiles = @(Get-ChildItem -LiteralPath $resolvedStage -File -Recurse | Sort-Object FullName)
if ($allFiles.Count -eq 0) {
    throw "No files found under stage directory: $resolvedStage"
}

foreach ($f in $allFiles) {
    $relPath = [System.IO.Path]::GetRelativePath($resolvedStage, $f.FullName).Replace('\', '/')
    # mdaq_gui.exe is explicitly authored in mdaq.wxs so Start Menu / Desktop shortcuts bind to it cleanly
    if ($relPath -ieq "mdaq_gui.exe") { continue }

    $parentRel = Split-Path -Parent $relPath
    if ($null -eq $parentRel) { $parentRel = "" }
    $parentRel = $parentRel.Replace('\', '/')
    $targetDirId = $dirIds[$parentRel]
    if (-not $targetDirId) {
        throw "Missing directory ID mapping for relative path: '$parentRel' (file: '$relPath')"
    }

    $cId = Get-StableId "cmp" $relPath
    $fId = Get-StableId "fil" $relPath
    $srcEsc = Escape-Xml $f.FullName

    [void]$compXml.AppendLine("      <Component Id=""$cId"" Directory=""$targetDirId"" Guid=""*"">")
    [void]$compXml.AppendLine("        <File Id=""$fId"" Source=""$srcEsc"" KeyPath=""yes"" />")
    [void]$compXml.AppendLine("      </Component>")
}

$harvestDir = Join-Path ([System.IO.Path]::GetTempPath()) ("mdaq_wix_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $harvestDir | Out-Null
$harvestWxs = Join-Path $harvestDir "harvest.wxs"

$harvestContent = @"
<?xml version="1.0" encoding="UTF-8"?>
<Wix xmlns="http://wixtoolset.org/schemas/v4/wxs">
  <Fragment>
    <DirectoryRef Id="INSTALLFOLDER">
$($dirTreeXml.ToString().TrimEnd())
    </DirectoryRef>
  </Fragment>
  <Fragment>
    <ComponentGroup Id="HarvestedFiles">
$($compXml.ToString().TrimEnd())
    </ComponentGroup>
  </Fragment>
</Wix>
"@

try {
    [System.IO.File]::WriteAllText($harvestWxs, $harvestContent, [System.Text.UTF8Encoding]::new($false))
    Write-Host "Building MSI: $outputFull (Version=$Version, Files=$($allFiles.Count))"
    & $WixExe build -arch x64 -ext WixToolset.Firewall.wixext -d "MsiVersion=$Version" -d "StageDir=$resolvedStage" -o $outputFull $resolvedTemplate $harvestWxs
    if ($LASTEXITCODE -ne 0) {
        throw "wix build failed with exit code $LASTEXITCODE"
    }
} finally {
    Remove-Item -LiteralPath $harvestDir -Recurse -Force -ErrorAction SilentlyContinue
}
