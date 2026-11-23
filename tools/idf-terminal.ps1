param([ValidateSet('build','flash','monitor')][string]$Action='build',[string]$Port='COM3',[ValidateSet('6.0.1','5.2.7')][string]$IdfVersion='6.0.1')
$ErrorActionPreference='Stop'
$taskRoot=Split-Path -Parent $PSScriptRoot
if($IdfVersion -eq '6.0.1') {
  $taskRegistry='D:\Espressif\idf-6.0.1\eim_idf.json'
  if(-not (Test-Path -LiteralPath $taskRegistry)){throw 'ESP-IDF 6.0.1 is not installed; see docs/esp-idf6-upgrade.md and use -IdfVersion 5.2.7 for the previous SDK.'}
  $taskInstall=(Get-Content -LiteralPath $taskRegistry -Raw | ConvertFrom-Json).idfInstalled | Where-Object { $_.name -eq 'v6.0.1' } | Select-Object -First 1
  $env:IDF_PATH=$taskInstall.path
  $env:IDF_TOOLS_PATH=Split-Path -Parent $taskInstall.idfToolsPath
  $taskPython=$taskInstall.python
  $taskBuild=Join-Path $taskRoot 'build_terminal_idf6'
} else {
  $env:IDF_PATH='D:\Espressif\frameworks\esp-idf-v5.2.7'
  $env:IDF_TOOLS_PATH='D:\Espressif'
  $taskPython='D:\Espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe'
  $taskBuild=Join-Path $taskRoot 'build_terminal'
}
$env:PROCESSOR_ARCHITECTURE='AMD64'
if(-not (Test-Path -LiteralPath $taskPython)){throw 'ESP-IDF Python environment is not ready.'}
$env:PATH=(Split-Path -Parent $taskPython)+';'+$env:PATH
$taskExport=& $taskPython "$env:IDF_PATH\tools\idf_tools.py" export --format key-value
if ($LASTEXITCODE -ne 0) { throw 'ESP-IDF tools export failed' }
foreach ($taskLine in $taskExport) {
  $taskSplit=$taskLine.IndexOf('='); if ($taskSplit -lt 1) { continue }
  $taskName=$taskLine.Substring(0,$taskSplit); $taskValue=$taskLine.Substring($taskSplit+1)
  if ($taskName -eq 'PATH') { $env:PATH=$taskValue.Replace('%PATH%',$env:PATH) }
  else { [Environment]::SetEnvironmentVariable($taskName,$taskValue,'Process') }
}
$env:IDF_CCACHE_ENABLE='0'
$taskArgs=@('--no-ccache','-B',$taskBuild)
if($IdfVersion -eq '6.0.1') {
  New-Item -ItemType Directory -Force -Path $taskBuild | Out-Null
  $taskConfig=Join-Path $taskBuild 'sdkconfig'
  if(-not (Test-Path -LiteralPath $taskConfig)) { Copy-Item -LiteralPath (Join-Path $taskRoot 'sdkconfig') -Destination $taskConfig }
  # New camera defaults select a different I2C driver and abort before app_main.
  # Keep the existing board bus compatible without disabling IDF's conflict check.
  $taskConfigText=[IO.File]::ReadAllText($taskConfig)
  $taskCompatibleConfig=$taskConfigText -replace '(?m)^(?:# )?CONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY[^\r\n]*','CONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY=y'
  $taskCompatibleConfig=$taskCompatibleConfig -replace '(?m)^(?:# )?CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW[^\r\n]*','# CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW is not set'
  if($taskCompatibleConfig -notmatch '(?m)^CONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY=y\r?$') { $taskCompatibleConfig+="`nCONFIG_SCCB_HARDWARE_I2C_DRIVER_LEGACY=y`n" }
  if($taskCompatibleConfig -notmatch '(?m)^# CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW is not set\r?$') { $taskCompatibleConfig+="`n# CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW is not set`n" }
  if($taskCompatibleConfig -ne $taskConfigText) { [IO.File]::WriteAllText($taskConfig,$taskCompatibleConfig,[Text.UTF8Encoding]::new($false)) }
  $taskArgs+=@('-D',"SDKCONFIG=$taskConfig")
}
if ($Action -ne 'build') { $taskArgs+=@('-p',$Port) }
$taskArgs+=$Action
Push-Location $taskRoot
try { & $taskPython "$env:IDF_PATH\tools\idf.py" @taskArgs; $taskResult=$LASTEXITCODE }
finally { Pop-Location }
exit $taskResult
