param(
    [Parameter(Mandatory)][string]$Prefix,
    [Parameter(Mandatory)][string]$ConsumerBin,
    [string]$ClientPrefix = $Prefix,
    [string]$ClientConsumerBin = $ConsumerBin,
    [switch]$WrongPassword,
    [Parameter(Mandatory)][string]$Receipt
)
$ErrorActionPreference = 'Stop'
$bin = Join-Path (Resolve-Path -LiteralPath $Prefix) 'bin'
$executables = (Resolve-Path -LiteralPath $ConsumerBin).Path
$clientBin = Join-Path (Resolve-Path -LiteralPath $ClientPrefix) 'bin'
$clientExecutables = (Resolve-Path -LiteralPath $ClientConsumerBin).Path
$run = [guid]::NewGuid().ToString('N')
$directory = Join-Path ([IO.Path]::GetTempPath()) ("rcp2p-" + $run)
[IO.Directory]::CreateDirectory($directory) | Out-Null
$password = [guid]::NewGuid().ToString('N')
$pairing = [guid]::NewGuid().ToString('N')
$children = @()
try {
    foreach ($role in 'server','client') {
        $info = [Diagnostics.ProcessStartInfo]::new()
        $roleExecutables = if ($role -eq 'server') { $executables } else { $clientExecutables }
        $roleBin = if ($role -eq 'server') { $bin } else { $clientBin }
        $info.FileName = Join-Path $roleExecutables "echo_$role.exe"
        $info.ArgumentList.Add($run.Substring(0,8))
        $info.WorkingDirectory = [IO.Directory]::CreateDirectory((Join-Path $directory $role)).FullName
        $info.UseShellExecute = $false
        $info.CreateNoWindow = $true
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $info.Environment['PATH'] = "$roleBin;$env:SystemRoot/System32;$env:SystemRoot"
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
        $progress = if ($output -match 'progress=(0x[0-9a-fA-F]+)') { $Matches[1] } else { $null }
        $reason = if ($err -match '(?:closed|endpoint_start) reason=(\d+)') { [int]$Matches[1] } else { $null }
        [pscustomobject]@{role=$child.Role; exit=$child.Process.ExitCode; path=$path; echo=($output -match 'binary_echo=passed'); auth_rejected=($reason -eq 6); progress=$progress; reason=$reason}
    }
    $passed = if ($WrongPassword) {
        @($rows | Where-Object { $_.echo -or $_.path -ne 'none' -or $_.exit -eq 0 }).Count -eq 0 -and @($rows | Where-Object auth_rejected).Count -ge 1
    } else {
        @($rows | Where-Object { !$_.echo -or $_.exit -ne 0 }).Count -eq 0
    }
    [ordered]@{topology='same machine, separate processes/directories, public DHT';wrong_password=[bool]$WrongPassword;passed=$passed;
        sdk_sha256=(Get-FileHash (Join-Path $bin 'redclaw_p2p-1.dll')).Hash;
        client_sdk_sha256=(Get-FileHash (Join-Path $clientBin 'redclaw_p2p-1.dll')).Hash;results=$rows} |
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
