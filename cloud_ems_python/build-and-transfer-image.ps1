$ErrorActionPreference = 'Stop'

$image = 'cloud-ems-mqtt:dev'
$server = 'ning292@120.55.184.134'
$archive = Join-Path $PSScriptRoot 'cloud-ems-mqtt-dev.tar'
$remoteArchive = '/tmp/cloud-ems-mqtt-dev.tar'

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    throw 'Docker CLI is missing. Install and start Docker Desktop, then rerun this script.'
}
if (-not (Get-Command ssh -ErrorAction SilentlyContinue) -or -not (Get-Command scp -ErrorAction SilentlyContinue)) {
    throw 'OpenSSH client commands ssh and scp are required.'
}

$architecture = (& ssh $server 'uname -m').Trim()
if ($LASTEXITCODE -ne 0) { throw 'Could not query the ECS architecture over SSH.' }
if ($architecture -ne 'x86_64') { throw "Expected an x86_64 ECS, got $architecture. Update the build platform before continuing." }

& docker build --platform linux/amd64 --tag $image $PSScriptRoot
if ($LASTEXITCODE -ne 0) { throw 'Docker image build failed.' }

& docker save --output $archive $image
if ($LASTEXITCODE -ne 0) { throw 'Could not export the Docker image.' }

& scp $archive "${server}:$remoteArchive"
if ($LASTEXITCODE -ne 0) { throw 'Could not transfer the image archive to ECS.' }

& ssh $server "docker load --input $remoteArchive"
if ($LASTEXITCODE -ne 0) { throw 'ECS could not import the Docker image. The archive remains at /tmp/cloud-ems-mqtt-dev.tar.' }

Write-Host "Image $image built for linux/amd64 and imported on ECS."
Write-Host "Local archive: $archive"
