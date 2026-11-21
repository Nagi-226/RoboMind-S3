param([ValidateSet('build','flash','monitor')][string]$Action='build',[string]$Port='COM3')
$ErrorActionPreference='Stop'
$taskRoot=Split-Path -Parent $PSScriptRoot
$env:IDF_PATH='D:\Espressif\frameworks\esp-idf-v5.2.7'
$env:IDF_TOOLS_PATH='D:\Espressif'
$env:PROCESSOR_ARCHITECTURE='AMD64'
$taskPython='D:\Espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe'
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
$taskArgs=@('--no-ccache','-B',(Join-Path $taskRoot 'build_terminal'))
if ($Action -ne 'build') { $taskArgs+=@('-p',$Port) }
$taskArgs+=$Action
Push-Location $taskRoot
try { & $taskPython "$env:IDF_PATH\tools\idf.py" @taskArgs; $taskResult=$LASTEXITCODE }
finally { Pop-Location }
exit $taskResult
