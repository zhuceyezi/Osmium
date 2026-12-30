$ErrorActionPreference = 'Stop'
& py -3 "$PSScriptRoot\scripts\build-aleafy.py" @args
exit $LASTEXITCODE
