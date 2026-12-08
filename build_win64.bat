@echo off
setlocal
call "C:\Program Files (x86)\Embarcadero\Studio\37.0\bin\rsvars.bat"
if errorlevel 1 (
    echo [ERROR] Could not find rsvars.bat in RAD Studio 13.2.
    exit /b 1
)

msbuild "%~dp0CppAgentPlugin.cbproj" /t:Build /p:Config=Debug /p:Platform=Win64
if errorlevel 1 (
    echo [ERROR] Win64 build failed.
    exit /b 1
)

echo [OK] Built Win64\Debug\CppAgentPlugin.bpl successfully.
endlocal
