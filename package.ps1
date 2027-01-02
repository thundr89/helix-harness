param([ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9_-]*$')][string]$Compare,[switch]$Publish,[switch]$StageOnly,[string]$Configuration='Release')
$ErrorActionPreference='Stop'
if($Configuration -ne 'Release' -or ($StageOnly -and $env:HELIX_PACKAGING -eq '1')){return}
Set-Location $PSScriptRoot
if($Publish -and ($Compare -or $StageOnly)){throw 'Invalid publish options'}
if(!$StageOnly){
 $before=$env:HELIX_PACKAGING
 try {
  $env:HELIX_PACKAGING='1'
  if(!(Test-Path build/CMakeCache.txt)){
   cmake -S . -B build -DHELIX_REQUIRE_RUNTIME=ON
   if($LASTEXITCODE){throw 'Configuration failed'}
  }
  cmake --build build --config Release --target Helix --parallel 6
  if($LASTEXITCODE){throw 'Release build failed'}
 } finally {$env:HELIX_PACKAGING=$before}
}
$src=Join-Path $PSScriptRoot 'build/ui/Release'
$test=Join-Path $PSScriptRoot Testbuild
$release=Join-Path $PSScriptRoot ReleaseBuild
$dst=if($Publish){$release}elseif($Compare){Join-Path $test "_$Compare"}else{$test}
function Get-PackageDigest($file){
 $stream=[IO.File]::OpenRead($file)
 $sha=[Security.Cryptography.SHA256]::Create()
 try{return [Convert]::ToBase64String($sha.ComputeHash($stream))}
 finally{$sha.Dispose();$stream.Dispose()}
}
function Assert-PackagePath($p){
 if(Test-Path -LiteralPath $p){
  $item=Get-Item -LiteralPath $p -Force
  if(!$item.PSIsContainer -or $item.LinkType -or $item.FullName -ne $p){throw "Unsafe package path $p"}
  if(Get-ChildItem -LiteralPath $p -Recurse -Force -Attributes ReparsePoint){throw "Linked entry in $p"}
 }
}
Assert-PackagePath $test
Assert-PackagePath $dst
if($Compare){New-Item -ItemType Directory -Force $test | Out-Null}
$cudaMajor=(Get-Content -LiteralPath 'build/helix-cuda-major.txt' -Raw).Trim()
if($cudaMajor -notmatch '^[0-9]+$'){throw 'Invalid CUDA version'}
$files=@('msvcp140.dll','msvcp140_1.dll','vcruntime140.dll','vcruntime140_1.dll','helix_agent_cli.exe','helix_backend_basalt.dll',"cudart64_$cudaMajor.dll","cublas64_$cudaMajor.dll","cublasLt64_$cudaMajor.dll",'syntax/languages.dll','languages/en.dll','languages/hu.dll','languages/de.dll','Helix.exe','HelixOverlay.exe','qwen4exp-40x256.prof','onnxruntime.dll','7zip/7z.dll','ffmpeg/aom.dll','ffmpeg/avcodec-62.dll','ffmpeg/avformat-62.dll','ffmpeg/avutil-60.dll','ffmpeg/swresample-6.dll','ffmpeg/swscale-9.dll')
# The in-process Strata backend (helix_backend_strata.dll) ships only when the
# build staged it beside Helix.exe; its CUDA runtime goes with it.
if((Get-Content -LiteralPath 'build/helix-strata-enabled.txt' -Raw).Trim() -eq '1'){
 $files+='helix_backend_strata.dll','msvcp140_atomic_wait.dll'
}
$ranker=(Get-Content -LiteralPath 'build/helix-ranker-enabled.txt' -Raw).Trim() -eq '1'
if($ranker){$files+='helix_cpu_ranker.exe','ranker/model_quint8_avx2.onnx','ranker/sentencepiece.bpe.model'}
$stage=Join-Path $PSScriptRoot ('.package-'+[guid]::NewGuid())
New-Item -ItemType Directory $stage | Out-Null
try{
 $cudaRoot=(Get-Content -LiteralPath 'build/helix-cuda-root.txt' -Raw).Trim()
 cmake "-DDEST=$stage" "-DCUDA_ROOT=$cudaRoot" -P third_party/licenses.cmake
 if($LASTEXITCODE){throw 'License staging failed'}
 if($ranker){
  $notices=Join-Path $stage 'licenses/cpu-ranker'
  New-Item -ItemType Directory -Force $notices | Out-Null
  Copy-Item -LiteralPath 'dev/cpu_agent/NOTICE.txt','dev/cpu_agent/Apache-2.0.txt' -Destination $notices
 }
 foreach($file in $files){
  $to=Join-Path $stage $file
  New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
  $from=Join-Path $src $file
  Copy-Item -LiteralPath $from -Destination $to
  if((Get-PackageDigest $from) -ne (Get-PackageDigest $to)){throw "Copy failed: $file"}
 }
 $prev="$stage-old"
 if(Test-Path -LiteralPath $dst){Move-Item -LiteralPath $dst -Destination $prev}
 try{Move-Item -LiteralPath $stage -Destination $dst}
 catch{if(Test-Path -LiteralPath $prev){Move-Item -LiteralPath $prev -Destination $dst};throw}
 if(Test-Path -LiteralPath $prev){
  if(!$Publish -and !$Compare){
   foreach($dir in Get-ChildItem -LiteralPath $prev -Directory -Force -Filter '_*'){Move-Item -LiteralPath $dir.FullName -Destination $dst}
  }
  Remove-Item -LiteralPath $prev -Recurse -Force
 }
 if($Publish -and (Test-Path -LiteralPath $test)){Remove-Item -LiteralPath $test -Recurse -Force}
 Write-Output "Packaged $dst"
}finally{if(Test-Path -LiteralPath $stage){Remove-Item -LiteralPath $stage -Recurse -Force}}

