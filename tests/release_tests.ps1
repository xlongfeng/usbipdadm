$ErrorActionPreference = "Stop"
$validator = Join-Path $PSScriptRoot "..\.github\scripts\validate-release-tag.ps1"

$valid = @(
    @{ Tag = "0.0.0"; Prerelease = $false },
    @{ Tag = "1.2.3"; Prerelease = $false },
    @{ Tag = "10.20.30"; Prerelease = $false },
    @{ Tag = "1.0.0-alpha"; Prerelease = $true },
    @{ Tag = "1.0.0-alpha.1"; Prerelease = $true },
    @{ Tag = "1.0.0-0.3.7"; Prerelease = $true },
    @{ Tag = "1.0.0-x.7.z.92"; Prerelease = $true },
    @{ Tag = "1.0.0-x-y-z.--"; Prerelease = $true },
    @{ Tag = "1.0.0-01a"; Prerelease = $true },
    @{ Tag = "1.0.0+001"; Prerelease = $false },
    @{ Tag = "1.0.0+build-with-hyphens.001"; Prerelease = $false },
    @{ Tag = "1.0.0-rc.1+exp.sha.5114f85"; Prerelease = $true }
)
foreach ($case in $valid) {
    $result = & $validator -Tag $case.Tag
    if ($result.Tag -cne $case.Tag -or $result.Version -cne $case.Tag -or
        $result.IsPrerelease -ne $case.Prerelease) {
        throw "Incorrect validation or prerelease classification for $($case.Tag)."
    }
}

$invalid = @(
    "", "v1.2.3", "V1.2.3", "1", "1.2", "1.2.3.4",
    "01.2.3", "1.02.3", "1.2.03", "1.2.3-01", "1.2.3-alpha.01",
    "1.2.3-", "1.2.3-alpha..1", "1.2.3-alpha_1",
    "1.2.3+", "1.2.3+build..1", "1.2.3+build_1",
    "1.2.3+build+more", " 1.2.3", "1.2.3 ", "1.2.3`n",
    ([string][char]0x0661 + ".2.3")
)
foreach ($tag in $invalid) {
    $rejected = $false
    try { & $validator -Tag $tag | Out-Null }
    catch { $rejected = $true }
    if (-not $rejected) { throw "Invalid tag was accepted: '$tag'." }
}

"All $($valid.Count + $invalid.Count) release tag tests passed."
