param([Parameter(Mandatory=$true)][string]$SensorDirectory)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$directory = (Resolve-Path -LiteralPath $SensorDirectory).Path
$assembly = [Reflection.Assembly]::LoadFrom((Join-Path $directory 'TaskbarMonitor.Sensors.dll'))
[TaskbarMonitor.Sensors.Bootstrap]::Initialize($directory) | Out-Null
$extra = $assembly.GetType('TaskbarMonitor.Sensors.AdditionalSensors')
$flags = [Reflection.BindingFlags]'NonPublic,Static'
$registryReader = $extra.GetMethod('ReadAidaRegistry', $flags)
$recordReader = $extra.GetMethod('ReadAidaValue', $flags)
if (!$registryReader -or !$recordReader -or !$extra.GetMethod('AidaWmi', $flags)) {
    throw 'AIDA64 Registry and WMI readers are missing'
}

$path = "Software\TaskbarMonitor.Aida64Test-$([Guid]::NewGuid())"
$key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($path)
try {
    foreach ($entry in @(
        @('TCPU1PKG', 'CPU1 Package', '61.5'),
        @('TCC-1-2', 'CPU #1 / Core #2', '65'),
        @('TGPU1DIO', 'GPU1 Diode', '53'),
        @('TGPU1MEM', 'GPU1 Memory', '99'),
        @('VCPU', 'CPU', '120'),
        @('TCPUMAX', 'CPU Package Maximum', '149'),
        @('TINCOMPLETE', '', '149')
    )) {
        if ($entry[1]) { $key.SetValue("Label.$($entry[0])", $entry[1]) }
        $key.SetValue("Value.$($entry[0])", $entry[2])
    }
    $key.SetValue('Label.TNOVALUE', 'CPU')
    $key.SetValue('Label.TBINARY', 'CPU')
    $key.SetValue('Value.TBINARY', [byte[]]@(1, 2, 3))
    $invalid = @('', 'garbage', 'NaN', 'Infinity', '-Infinity', '-1', '0', '151', '58,5')
    for ($i = 0; $i -lt $invalid.Count; ++$i) {
        $key.SetValue("Label.TINVALID$i", 'CPU')
        $key.SetValue("Value.TINVALID$i", $invalid[$i])
    }
    $values = [object[]]@($key, [double]-1, [double]-1)
    $registryReader.Invoke($null, $values) | Out-Null
    if ($values[1] -ne 65 -or $values[2] -ne 53) {
        throw "AIDA64 Registry pairing/validation: CPU=$($values[1]); GPU=$($values[2])"
    }
    $key.DeleteValue('Value.TCC-1-2')
    $values = [object[]]@($key, [double]-1, [double]-1)
    $registryReader.Invoke($null, $values) | Out-Null
    if ($values[1] -ne 61.5 -or $values[2] -ne 53) { throw 'AIDA64 Registry refresh retained a removed value' }

    foreach ($entry in @(
        @('TCPUPKG', 'CPU Package', '61.5', 61.5, -1),
        @('TCPU2PKG', 'CPU2 Package', '61.5', 61.5, -1),
        @('TCPUDIO', 'CPU Diode', '62.5', 62.5, -1),
        @('TCC-2-128', 'CPU #2 / Core #128', '63.5', 63.5, -1),
        @('TGPU1DIO', 'GPU1 Diode', '53.25', -1, 53.25),
        @('TGPU2HOT', 'GPU2 Hot Spot', '75', -1, 75),
        @('TGPU1MEM', 'GPU1 Memory', '99', -1, -1),
        @('TCPU1MAX', 'CPU1 Package Maximum', '99', -1, -1),
        @('TCC-1-2', 'CPU #1 / Core #2 Distance to TjMax', '35', -1, -1),
        @('SGPU1UTI', 'GPU Temperature', '99', -1, -1),
        @('', 'CPU', '99', -1, -1),
        @('TCPU', $null, '99', -1, -1),
        @('TCPU', 'CPU', $null, -1, -1)
    )) {
        $values = [object[]]@($entry[0], $entry[1], $entry[2], [double]-1, [double]-1)
        $recordReader.Invoke($null, $values) | Out-Null
        if ($values[3] -ne $entry[3] -or $values[4] -ne $entry[4]) { throw "AIDA64 WMI record: $($entry[0])" }
    }
    foreach ($text in $invalid) {
        $values = [object[]]@('TCPU', 'CPU', $text, [double]-1, [double]-1)
        $recordReader.Invoke($null, $values) | Out-Null
        if ($values[3] -ne -1 -or $values[4] -ne -1) { throw "Accepted invalid AIDA64 value: $text" }
    }

    $prefer = $extra.GetMethod('Prefer', $flags)
    foreach ($entry in @(
        @(70, 7, $true, 61.5, 7, 61.5, 7),
        @(53, 7, $false, -1, 0, 53, 7),
        @(70, 7, $true, 60, 5, 60, 5),
        @(53, 7, $false, 50, 2, 50, 2),
        @(61.5, 7, $true, 70, 11, 61.5, 7)
    )) {
        $values = [object[]]@([double]$entry[0], [int]$entry[1], [bool]$entry[2], [double]$entry[3], [int]$entry[4])
        $prefer.Invoke($null, $values) | Out-Null
        if ($values[3] -ne $entry[5] -or $values[4] -ne $entry[6]) { throw 'AIDA64 fallback/source priority' }
    }
    $values = [object[]]@($null, [double]-1, [double]-1)
    $registryReader.Invoke($null, $values) | Out-Null
    if ($values[1] -ne -1 -or $values[2] -ne -1) { throw 'Missing AIDA64 Registry export produced readings' }
    $xml = '<temp><label>CPU #1 / Core #2</label><value>61.5</value></temp><temp><label>GPU1 Diode</label><value>53</value></temp>'
    $values = [object[]]@($xml, [double]-1, [double]-1)
    $extra.GetMethod('ParseAida', $flags).Invoke($null, $values) | Out-Null
    if ($values[1] -ne 61.5 -or $values[2] -ne 53) { throw 'AIDA64 shared-memory default labels' }
    [TaskbarMonitor.Sensors.Bootstrap]::SelfCheck('') | Out-Null
    Write-Host 'AIDA64 Registry, WMI record, fallback priority, and bridge checks passed'
} finally {
    $key.Dispose()
    [Microsoft.Win32.Registry]::CurrentUser.DeleteSubKeyTree($path)
}
