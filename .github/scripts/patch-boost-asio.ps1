param([Parameter(Mandatory)][string] $BoostRoot)

$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot 'patch-boost-asio.py'
$patch = Join-Path $PSScriptRoot '../../dist/windows/boost-asio-shutdown.patch'
python $script $BoostRoot $patch
if ($LASTEXITCODE -ne 0) { throw 'Could not apply and verify the Boost.Asio shutdown patch.' }
