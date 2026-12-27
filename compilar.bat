@echo off
cd /d "%~dp0"
cmake -B build -A x64 || goto fin
cmake --build build --config Release || goto fin
explorer "build\Deejaycito_artefacts\Release"
:fin
pause
