$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$dir = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../Lab/update'))
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$rev = [int](Get-Content "$PSScriptRoot\revision.txt")
$public = (Get-Content "$PSScriptRoot\modulus.txt" -Raw).Trim()
if ($rev -lt 1 -or $rev -gt 999999999 -or $public -notmatch '^[a-zA-Z0-9+/]{512}$') {throw 'Invalid build metadata'}
('static class Build { public const int Revision = '+$rev+'; public const string Modulus = "'+$public+'"; }') | Set-Content "$dir\Build.cs" -Encoding utf8NoBOM
& "$env:SystemRoot/Microsoft.NET/Framework64/v4.0.30319/csc.exe" /nologo /optimize+ /codepage:65001 /target:winexe /r:System.IO.Compression.dll /r:System.Windows.Forms.dll /r:System.Drawing.dll "/out:$dir\MontickUpdate.exe" "$dir\Build.cs" "$PSScriptRoot\Updater.cs"

