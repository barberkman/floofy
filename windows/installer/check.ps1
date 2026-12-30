# Tries the installer for real: on a PC without Floofy, over a published version with its service on,
# over itself with the display driver installed, and away again. For the build machines only: it
# ends every Floofy, and deletes the settings of whoever runs it.
#
#   windows\installer\check.ps1 -First Floofy-Setup-v0.1.9.exe -Second Floofy-Setup-v0.1.10.exe -Old <unpacked zip of v0.1.8>
param(
  [Parameter(Mandatory)] [string] $First,
  [Parameter(Mandatory)] [string] $Second,
  [Parameter(Mandatory)] [string] $Old
)
$ErrorActionPreference = 'Stop'
if (-not $env:GITHUB_ACTIONS) { throw 'Only for the build machines, see above.' }

$app = "$env:ProgramFiles\Floofy"
$settings = "$env:APPDATA\floofy\settings.ini"
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$parameters = 'HKLM:\SYSTEM\CurrentControlSet\Services\FloofyService\Parameters'
$link = "$env:ProgramData\Microsoft\Windows\Start Menu\Programs\Floofy.lnk"
$failures = 0

function Check([string] $what, [bool] $ok, $seen = '') {
  if ($ok) { "ok    $what"; return }
  "FAIL  $what   $seen"
  "::error title=Installer::$what   $seen" # shown on the page of the run, without a look at the log
  $script:failures++
}
# Waits a while for something that takes a moment.
function Await([scriptblock] $condition, [int] $seconds = 20) {
  for ($i = 0; $i -lt $seconds * 5; $i++) { if (& $condition) { return $true }; Start-Sleep -Milliseconds 200 }
  return $false
}
function VersionOf([string] $file) { [regex]::Match($file, 'v([0-9.]+)\.exe$').Groups[1].Value }
function Floofys { @(Get-Process Floofy -ErrorAction SilentlyContinue) }
# Not Start-Process -Wait: that also waits for the Floofy that the installer opens.
function Run([string] $exe, [string] $arguments) {
  $process = Start-Process $exe $arguments -PassThru
  $null = $process.Handle
  if (-not $process.WaitForExit(180000)) { $process.Kill(); return 'did not end' }
  return $process.ExitCode
}
function Install([string] $setup) {
  $log = "$env:TEMP\setup.log"
  $code = Run $setup "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=`"$log`""
  Check "$(Split-Path $setup -Leaf) ends well" ($code -eq 0) $code
  if ($code -ne 0) { Get-Content $log -Tail 40 }
  Select-String $log -Pattern '\.exe .*: -?\d+$|--quit: ' | ForEach-Object { "        $($_.Line -replace '^\S+ \S+\s+', '')" }
}
function CheckInstalled([string] $setup) {
  $version = VersionOf $setup
  Check 'Floofy runs from Program Files' (Await { (Floofys).Path -eq "$app\Floofy.exe" }) ((Floofys).Path)
  Check 'and only once' ((Floofys).Count -eq 1) (Floofys).Count
  Check "Floofy.exe is $version" ((Get-Item "$app\Floofy.exe").VersionInfo.ProductVersion -eq $version) (Get-Item "$app\Floofy.exe").VersionInfo.ProductVersion
  Check "FloofyService.exe is $version" ((Get-Item "$app\FloofyService.exe").VersionInfo.ProductVersion -eq $version)
  $entry = Get-ItemProperty 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' | Where-Object DisplayName -like 'Floofy*'
  Check "Windows lists it as $version" (@($entry).Count -eq 1 -and $entry.DisplayVersion -eq $version) $entry.DisplayVersion
  Check 'it is in the Start menu' (Test-Path $link)
  $rule = @(Get-NetFirewallRule -DisplayName 'Floofy' -ErrorAction SilentlyContinue)
  Check 'one firewall rule lets it listen' ($rule.Count -eq 1 -and ($rule | Get-NetFirewallApplicationFilter).Program -eq "$app\Floofy.exe") $rule.Count
}
function KeyOfService { $p = Get-ItemProperty $parameters; "$($p.Port) $([Convert]::ToHexString($p.Key))" }
function Autostart { (Get-ItemProperty $run -ErrorAction SilentlyContinue).Floofy }
function Uninstall {
  # It goes on as a copy of itself, so that it can delete itself.
  $null = Run "$app\unins000.exe" '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
  Check 'the files are gone' (Await { -not (Test-Path $app) } 60) (Get-ChildItem $app -ErrorAction SilentlyContinue | Select-Object -First 5 -ExpandProperty Name)
  Check 'no Floofy runs' ((Floofys).Count -eq 0)
  Check 'the service is gone' (-not (Get-Service FloofyService -ErrorAction SilentlyContinue))
  Check 'the firewall rules are gone' (-not (Get-NetFirewallRule -DisplayName 'Floofy*' -ErrorAction SilentlyContinue))
  Check 'it does not start with Windows' (-not (Autostart)) (Autostart)
  Check 'it is not in the Start menu' (-not (Test-Path $link))
  Check 'the driver is gone' (-not (Get-PnpDevice | Where-Object InstanceId -like 'ROOT\FLOOFYDISPLAY\*'))
  Check 'its certificate is gone' (-not (Get-ChildItem Cert:\LocalMachine\Root, Cert:\LocalMachine\TrustedPublisher | Where-Object Subject -like '*Floofy*'))
  Check 'the settings are still there' (Test-Path $settings)
}
function WriteSettings([string[]] $lines) {
  $null = New-Item (Split-Path $settings) -ItemType Directory -Force
  Set-Content $settings (@('[General]', 'role=2', 'listenPort=47600') + $lines)
}

'--- A PC without Floofy'
WriteSettings 'slaveKey=installer check'
Install $First
CheckInstalled $First
Check 'it starts with Windows, in the tray' ((Autostart) -eq "`"$app\Floofy.exe`" --tray") (Autostart)
Check 'there is no service that nobody turned on' (-not (Get-Service FloofyService -ErrorAction SilentlyContinue))
Check '--quit ends it' ((Run "$app\Floofy.exe" '--quit') -eq 0 -and (Floofys).Count -eq 0) (Floofys).Count
Check '--quit has nothing to do without one' ((Run "$app\Floofy.exe" '--quit') -eq 0)
Start-Process "$app\Floofy.exe" '--tray'
Start-Sleep -Seconds 6
Check '--tray shows no window' ((Floofys).Count -eq 1 -and (Floofys)[0].MainWindowHandle -eq 0) (Floofys).MainWindowTitle
Start-Process "$app\Floofy.exe"
Check 'started again, the window comes' (Await { (Floofys).Count -eq 1 -and (Floofys)[0].MainWindowTitle -eq 'Floofy' })
Uninstall

''
"--- Over $(Split-Path $Old -Leaf) from the zip, with its service on"
WriteSettings 'slaveKey=installer check'
Check 'the old service is installed' ((Run "$Old\FloofyService.exe" "--install `"$settings`"") -eq 0)
WriteSettings "slaveBulkKey=$('ab' * 32)" # as Floofy leaves it then
Start-Process "$Old\Floofy.exe"
Check 'the old Floofy runs' (Await { (Floofys).Path -eq "$Old\Floofy.exe" })
$before = KeyOfService
Install $First
CheckInstalled $First
Check 'the service runs' (Await { (Get-Service FloofyService).Status -eq 'Running' })
Check 'with the port and key it had' ((KeyOfService) -eq $before)
Check 'the settings are as they were' ((Get-Content $settings) -contains "slaveBulkKey=$('ab' * 32)") (Get-Content $settings)

''
'--- Over itself, with the display driver, and not starting with Windows'
Check 'the driver is installed' ((Run "$app\FloofyService.exe" '--install-display') -eq 0)
$device = Get-PnpDevice | Where-Object InstanceId -like 'ROOT\FLOOFYDISPLAY\*'
$installed = ($device | Get-PnpDeviceProperty DEVPKEY_Device_InstallDate).Data
Check 'the start with Windows is turned off' ((Run "$app\Floofy.exe" '--autostart off') -eq 0 -and -not (Autostart))
$null = New-Item "$app\Qt5Old.dll", "$app\qml\Old" -ItemType File
$pidBefore = (Floofys)[0].Id
Start-Sleep -Seconds 2
Install $Second
CheckInstalled $Second
Check 'it is another process' ((Floofys)[0].Id -ne $pidBefore)
Check 'the service runs' (Await { (Get-Service FloofyService).Status -eq 'Running' })
Check 'with the port and key it had' ((KeyOfService) -eq $before)
Check 'the start with Windows is still off' (-not (Autostart)) (Autostart)
Check 'old files are gone' (-not (Test-Path "$app\Qt5Old.dll") -and -not (Test-Path "$app\qml\Old"))
$device = Get-PnpDevice | Where-Object InstanceId -like 'ROOT\FLOOFYDISPLAY\*'
Check 'the driver was left alone' ($device.Status -eq 'OK' -and ($device | Get-PnpDeviceProperty DEVPKEY_Device_InstallDate).Data -eq $installed) $device.Status
Uninstall
Check 'and know of no service any more' (-not ((Get-Content $settings) -like 'slaveBulkKey*'))

''
if ($failures) { "$failures of the checks failed"; exit 1 }
'all is well'
