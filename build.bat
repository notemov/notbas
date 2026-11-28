@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1

if not exist build mkdir build

echo [1/4] Compiling notbas_apo.dll ...
cl /nologo /O2 /EHsc /MT /utf-8 /W3 /LD src\notbas_apo.cpp /Fe:build\notbas_apo.dll /Fo:build\ /link /DEF:src\notbas_apo.def /NODEFAULTLIB:atls.lib
if errorlevel 1 exit /b 1

echo [2/4] Compiling notbas.exe ...
rc /nologo /i . /fo build\notbas_app.res src\notbas_app.rc
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /MT /utf-8 /W3 src\notbas_app.cpp build\notbas_app.res /Fe:build\notbas.exe /Fo:build\ /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED
if errorlevel 1 exit /b 1

echo [3/4] Compiling test_apo.exe ...
cl /nologo /O2 /EHsc /MT /utf-8 /W3 src\test_apo.cpp /Fe:build\test_apo.exe /Fo:build\ /link /NODEFAULTLIB:atls.lib
if errorlevel 1 exit /b 1

echo [4/4] Compiling NotBas_Kurulum.exe ...
rc /nologo /i . /fo build\notbas_setup.res src\notbas_setup.rc
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /MT /utf-8 /W3 src\notbas_setup.cpp build\notbas_setup.res /Fe:build\NotBas_Kurulum.exe /Fo:build\ /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED
if errorlevel 1 exit /b 1

copy /Y build\notbas.exe notbas.exe >nul
copy /Y build\notbas_apo.dll notbas_apo.dll >nul
copy /Y build\NotBas_Kurulum.exe NotBas_Kurulum.exe >nul

echo Build succeeded!
