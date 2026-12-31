param(
    [Parameter(Mandatory = $true)]
    [AllowEmptyString()]
    [string]$Tag
)

$ErrorActionPreference = "Stop"
# SemVer 2.0.0 grammar with ASCII digits.
$pattern = '\A(?<major>0|[1-9][0-9]*)\.(?<minor>0|[1-9][0-9]*)\.(?<patch>0|[1-9][0-9]*)(?:-(?<prerelease>(?:0|[1-9][0-9]*|[0-9]*[A-Za-z-][0-9A-Za-z-]*)(?:\.(?:0|[1-9][0-9]*|[0-9]*[A-Za-z-][0-9A-Za-z-]*))*))?(?:\+(?<metadata>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?\z'
$version = [regex]::Match($Tag, $pattern)
if (-not $version.Success) {
    throw "Invalid SemVer release tag '$Tag'. Use MAJOR.MINOR.PATCH without a prefix, with optional -prerelease and +build metadata."
}

[pscustomobject]@{
    Tag = $Tag
    Version = $Tag
    IsPrerelease = $version.Groups["prerelease"].Success
}
