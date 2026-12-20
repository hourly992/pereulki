[CmdletBinding()]
param([string]$Project,[string]$Tag,[switch]$OnlyMaterials,[switch]$OnlyPack)
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $Project).Path
$engine='C:\Program Files\Epic Games\UE_5.8\Engine'
$projectFile=Join-Path $root 'Pereulki.uproject'
$editor=Join-Path $engine 'Binaries\Win64\UnrealEditor-Cmd.exe'
$tool=Join-Path $engine 'Binaries\Win64\UnrealPak.exe'
if($Tag -notmatch '^[A-Za-z0-9_]+$'){throw 'Invalid run tag'}
$job=Join-Path "$root\Saved\BusStop08" $Tag
$cook=Join-Path $job 'Windows'
$log=Join-Path $job 'Cook.log'
$base=Join-Path $root 'Content'
$kit=Join-Path $base 'Pereulki\BusStop08'
$names=@(Get-ChildItem -LiteralPath $kit -Recurse -Filter '*.uasset' -File | Sort-Object Name | ForEach-Object {$_.FullName.Substring($base.Length+1).Replace('\','/')})
if($names.Count -ne 56){throw 'Expected 56 stop assets'}

if(!$OnlyMaterials){$names+='Pereulki/Maps/Street.umap'}
$pkg=@($names | ForEach-Object {'/Game/'+$_.Substring(0,$_.LastIndexOf('.'))})
$files=@($names | ForEach-Object {'Pereulki/Content/'+$_})
if(!$OnlyPack) {
    if(Test-Path -LiteralPath $job){throw 'Select a new cook tag'}
    New-Item -ItemType Directory -Path $job | Out-Null
    $uargs=@(
        ('"'+$projectFile+'"'),('-abslog="'+$log+'"'),'-unattended','-nullrhi','-NoAssetRegistryCacheWrite',
        '-nosplash','-nosound','-NoCrashDialog','-nop4','-NoAnalytics','-ddc=InstalledNoZenLocalFallback',
        '-run=cook','-targetplatform=Windows','-cooksinglepackage','-skipsoftreferences','-skiphardreferences','-skipzenstore','-unversioned',
        ('-package='+($pkg -join '+')),('-outputdir="'+$cook+'"'),
        '-ini:Game:[/Script/UnrealEd.ProjectPackagingSettings]:bShareMaterialShaderCode=False',
        '-ini:Engine:[ConsoleVariables]:Editor.AsyncAssetCompilationMaxMemoryUsage=2')
    $p=Start-Process -FilePath $editor -WorkingDirectory $root -ArgumentList $uargs -WindowStyle Hidden -Wait -PassThru
    $issues=@(Select-String -LiteralPath $log -Pattern 'Error:|Failed to compile Material|Failed to compile shader|Default Material will be used|Success -|Fatal error' -Encoding UTF8)
    $issues | Select-Object -Last 32 | ForEach-Object {$_.Line}
    if($p.ExitCode -or !($issues | Where-Object Line -Match 'Success - 0 error') -or ($issues | Where-Object Line -Match 'Failed to compile|Default Material will be used')){
        throw "Unsuccessful cook. Exit $($p.ExitCode)"
    }
}
foreach($entry in $files){if(!(Test-Path -LiteralPath (Join-Path $cook $entry) -PathType Leaf)){throw "Not cooked: $entry"}}
if($OnlyMaterials){return}
$prefix='Pereulki-BusStop08-Windows_6_P'
$target=Join-Path $job 'Package'
New-Item -ItemType Directory -Force -Path $target | Out-Null
$meta=Join-Path $cook 'Pereulki\Metadata'
$manifest=Join-Path $meta 'packagestore.manifest'
$scriptObjects=Join-Path $meta 'scriptobjects.bin'
$pak=Join-Path $target "$prefix.pak"
$toc=Join-Path $target "$prefix.utoc"
$cas=Join-Path $target "$prefix.ucas"
$resp=Join-Path $job 'IoFiles.txt'
$cmds=Join-Path $job 'IoCommands.txt'
$conf=Join-Path $job 'PakFiles.txt'
$paths=foreach($name in $files) {
    $file=Join-Path $cook $name
    foreach($ext in [IO.Path]::GetExtension($file),'.ubulk','.uptnl'){
        $side=[IO.Path]::ChangeExtension($file,$ext)
        if(Test-Path -LiteralPath $side -PathType Leaf) {
            $relative=[IO.Path]::ChangeExtension($name,$ext)
            '"{0}" "../../../{1}" -compress' -f $side,$relative
        }
    }
}
Set-Content -LiteralPath $resp -Value $paths -Encoding utf8BOM
Set-Content -LiteralPath $cmds -Value ('-Output="{0}" -ContainerName={1} -ResponseFile="{2}"' -f $toc,$prefix,$resp) -Encoding utf8BOM
$global=Join-Path $job 'global.utoc'
$packlog=Join-Path $job 'IoStore.log'
& $tool $projectFile "-CreateGlobalContainer=$global" "-PackageStoreManifest=$manifest" "-CookedDirectory=$cook" "-Commands=$cmds" "-ScriptObjects=$scriptObjects" -compressionformats=Oodle -compressmethod=Kraken -compresslevel=4 -WriteBackMetadataToAssetRegistry=Disabled -platform=Windows -unattended *> $packlog
if($LASTEXITCODE -or !(Test-Path -LiteralPath $toc) -or !(Test-Path -LiteralPath $cas)){
   Get-Content -LiteralPath $packlog -Tail 35
   throw 'IoStore assembly failed'
}
$descriptor=Join-Path $root 'Transfer\BusStop08\stop.json'
Set-Content -LiteralPath $conf -Value ('"{0}" "../../../Pereulki/Content/Pereulki/Data/BusStop08.json" -compress' -f $descriptor) -Encoding utf8BOM
& $tool $pak "-Create=$conf" -unattended *> (Join-Path $job 'Pak.log')
if($LASTEXITCODE -or !(Test-Path -LiteralPath $pak)){throw 'PAK assembly failed'}
Get-Item -LiteralPath $pak,$toc,$cas | Format-Table Name,Length
if((Get-Item -LiteralPath $cas).Length -lt 1000000){throw 'Insufficient cooked data'}
