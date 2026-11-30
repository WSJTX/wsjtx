param(
    [Parameter(Mandatory = $true)][string] $Installer
)

$ErrorActionPreference = 'Stop'
$package = Get-Item -LiteralPath $Installer
$destination = Join-Path $env:RUNNER_TEMP "wsjtx installer smoke $([guid]::NewGuid().ToString('N'))"
$process = Start-Process -FilePath $package.FullName -ArgumentList "/S /D=$destination" -PassThru
if (-not $process.WaitForExit(180000)) {
    $process.Kill($true)
    throw "The NSIS installer did not exit within 180 seconds"
}
if ($process.ExitCode -ne 0) {
    throw "The NSIS installer returned $($process.ExitCode)"
}
if (-not (Test-Path -LiteralPath (Join-Path $destination 'bin/wsjtx.exe'))) {
    throw "The NSIS installer did not install WSJT-X in the requested directory"
}
"destination=$destination" >> $env:GITHUB_OUTPUT
