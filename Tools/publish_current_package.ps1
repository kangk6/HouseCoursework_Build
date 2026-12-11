param(
    [Parameter(Mandatory=$true)][string]$Version,
    [Parameter(Mandatory=$true)][string]$Candidate,
    [Parameter(Mandatory=$true)][string]$EvidenceRoot,
    [Parameter(Mandatory=$true)][string]$Destination,
    [string]$EngineRoot='',
    [switch]$CheckOnly
)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../Team/PythonRuntime.ps1')
$arguments=@((Join-Path $PSScriptRoot 'publish_package.py'),'--version',$Version,'--candidate',$Candidate,'--evidence',$EvidenceRoot,'--destination',$Destination)
if($CheckOnly){$arguments+='--check-only'}
& (Resolve-TeamPython $EngineRoot) @arguments
if($LASTEXITCODE -ne 0){throw 'Publication verification failed; inspect the reported reason.'}
