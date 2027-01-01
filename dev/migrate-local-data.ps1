$ErrorActionPreference='Stop'
$base=[Environment]::GetFolderPath('LocalApplicationData')
$old=Join-Path $base HelixUI
$new=Join-Path $base HELIX
if(!(Test-Path -LiteralPath $old)){return}
if((Get-Item -LiteralPath $old -Force).LinkType){
 if((Get-Item -LiteralPath $old -Force).Target -eq $new){return}
 throw "Unexpected link at $old"
}
if(Get-Process Helix -ErrorAction SilentlyContinue){throw 'Close Helix first'}
New-Item -ItemType Directory -Force -Path $new | Out-Null
if((Get-Item -LiteralPath $new).LinkType){throw 'Unexpected target link'}
$items=@(Get-ChildItem -LiteralPath $old -Force)
foreach($i in $items){
 if(Test-Path -LiteralPath (Join-Path $new $i.Name)){throw "Conflict: $($i.Name)"}
}
$moved=@()
try{
 foreach($i in $items){
  Move-Item -LiteralPath $i.FullName -Destination $new
  $moved+=$i.Name
 }
 [IO.Directory]::Delete($old,$false)
 New-Item -ItemType Junction -Path $old -Target $new | Out-Null
}catch{
 if(!(Test-Path -LiteralPath $old)){New-Item -ItemType Directory -Path $old | Out-Null}
 if(!(Get-Item -LiteralPath $old -Force).LinkType){
  foreach($name in $moved){Move-Item -LiteralPath (Join-Path $new $name) -Destination $old}
 }
 throw
}
