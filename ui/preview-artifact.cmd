@echo off
setlocal
set "exe=%~dp0..\build\ui\Release\Helix.exe"
if not exist "%exe%" (
    echo Build the Helix Release target first.
    exit /b 1
)
start "HELIX Artifact" "%exe%" --preview --dark --artifact=ui/ARTIFACT.md
