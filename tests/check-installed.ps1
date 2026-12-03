param(
    [Parameter(Mandatory)][string]$Prefix,
    [Parameter(Mandatory)][string]$ConsumerBin,
    [switch]$WrongPassword,
    [Parameter(Mandatory)][string]$Receipt
)
$ErrorActionPreference = 'Stop'
$bin = Join-Path (Resolve-Path -LiteralPath $Prefix) 'bin'
$executables = (Resolve-Path -LiteralPath $ConsumerBin).Path
$run = [guid]::NewGuid().ToString('N')
$directory = Join-Path ([IO.Path]::GetTempPath()) ("rcp2p-" + $run)
[IO.Directory]::CreateDirectory($directory) | Out-Null
$password = [guid]::NewGuid().ToString('N')
$pairing = [guid]::NewGuid().ToString('N')
$children = @()
try {
    foreach ($role in 'server','client') {
        $info = [Diagnostics.ProcessStartInfo]::new()
        $info.FileName = Join-Path $executables "echo_$role.exe"
        $info.ArgumentList.Add($run.Substring(0,8))
        $info.WorkingDirectory = [IO.Directory]::CreateDirectory((Join-Path $directory $role)).FullName
        $info.UseShellExecute = $false
        $info.CreateNoWindow = $true
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $info.Environment['PATH'] = "$bin;$env:SystemRoot/System32;$env:SystemRoot"
        $info.Environment['RCP2P_PAIRING_SECRET'] = $pairing
        $info.Environment['RCP2P_PASSWORD'] = if ($WrongPassword -and $role -eq 'client') { [guid]::NewGuid().ToString('N') } else { $password }
        $process = [Diagnostics.Process]::Start($info)
        $children += [pscustomobject]@{Role=$role; Process=$process; Stdout=$process.StandardOutput.ReadToEndAsync(); Stderr=$process.StandardError.ReadToEndAsync()}
    }
    $rows = foreach ($child in $children) {
        if (!$child.Process.WaitForExit(230000)) { throw "Timed out waiting for $($child.Role)" }
        $output = $child.Stdout.Result
        $err = $child.Stderr.Result
        $path = if ($output -match 'selected_path=(direct|relay|unknown)') { $Matches[1] } else { 'none' }
        [pscustomobject]@{role=$child.Role; exit=$child.Process.ExitCode; path=$path; echo=($output -match 'binary_echo=passed'); auth_rejected=($err -match 'closed reason=6\b')}
    }
    $passed = if ($WrongPassword) {
        @($rows | Where-Object { $_.echo -or $_.path -ne 'none' -or $_.exit -eq 0 }).Count -eq 0 -and @($rows | Where-Object auth_rejected).Count -ge 1
    } else {
        @($rows | Where-Object { !$_.echo -or $_.exit -ne 0 }).Count -eq 0
    }
    [ordered]@{topology='same machine, separate processes/directories, public DHT';wrong_password=[bool]$WrongPassword;passed=$passed;
        sdk_sha256=(Get-FileHash (Join-Path $bin 'redclaw_p2p-1.dll')).Hash;results=$rows} |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $Receipt -Encoding utf8
    if (!$passed) {throw 'Installed SDK echo acceptance failed'}
} finally {
    foreach ($child in $children) { if (!$child.Process.HasExited) { $child.Process.Kill(); $child.Process.WaitForExit() }; $child.Process.Dispose() }
    foreach ($role in 'server','client') {
        $sub = Join-Path $directory $role
        if ([IO.Directory]::Exists($sub)) { [IO.Directory]::Delete($sub, $false) }
    }
    [IO.Directory]::Delete($directory,$false)
}
