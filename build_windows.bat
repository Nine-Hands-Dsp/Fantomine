@echo off
chcp 65001 >nul
setlocal EnableExtensions
REM ============================================================
REM  Fantomine (NINE HANDS | DSP) - compilation locale Windows
REM  Prerequis : Visual Studio 2022 (ou Build Tools 2022) avec
REM  "Developpement Desktop en C++" (CMake et Git sont inclus).
REM  Double-cliquez sur ce fichier : le plugin compile se retrouve
REM  dans le dossier VST3 a cote de ce script.
REM ============================================================
cd /d "%~dp0"

REM --- CMake et Git : ceux du PATH, sinon ceux fournis avec Visual Studio
where cmake >nul 2>nul
if errorlevel 1 call :findvs
where cmake >nul 2>nul
if errorlevel 1 (
  echo [ERREUR] CMake introuvable. Installez Visual Studio 2022 avec "Developpement Desktop en C++".
  goto :fail
)

REM --- JUCE : dossier JUCE local s'il existe (a cote du projet ou un niveau au-dessus), sinon telechargement automatique (JUCE 9.0.4)
set "JUCEOPT="
if exist "%~dp0JUCE\CMakeLists.txt"    set "JUCEOPT=-DJUCE_LOCAL_PATH=%~dp0JUCE"
if exist "%~dp0..\JUCE\CMakeLists.txt" set "JUCEOPT=-DJUCE_LOCAL_PATH=%~dp0..\JUCE"
if defined JUCEOPT (echo JUCE local : %JUCEOPT%) else (echo JUCE sera telecharge depuis github.com/juce-framework/JUCE ^(premiere fois seulement^).)

echo.
echo === Configuration ===
cmake -S . -B build -A x64 %JUCEOPT%
if errorlevel 1 (
  REM configuration ratee : on efface le telechargement de JUCE incomplet pour repartir proprement la prochaine fois
  if exist "build\_deps\juce-subbuild" rmdir /s /q "build\_deps\juce-subbuild"
  goto :fail
)

echo.
echo === Compilation (Release) ===
cmake --build build --config Release --parallel
if errorlevel 1 goto :fail

set "OUT=build\Fantomine_artefacts\Release\VST3\Fantomine.vst3"
if not exist "%OUT%" (
  echo [ERREUR] Plugin introuvable : %OUT%
  goto :fail
)
if exist "VST3\Fantomine.vst3" rmdir /s /q "VST3\Fantomine.vst3"
xcopy /e /i /q /y "%OUT%" "VST3\Fantomine.vst3" >nul
echo.
echo === Termine ===
echo Plugin : %~dp0VST3\Fantomine.vst3

REM --- Installation dans le dossier VST3 commun (necessite les droits administrateur)
if exist "%CommonProgramFiles%\VST3\Fantomine.vst3" rmdir /s /q "%CommonProgramFiles%\VST3\Fantomine.vst3" 2>nul
xcopy /e /i /q /y "%OUT%" "%CommonProgramFiles%\VST3\Fantomine.vst3" >nul 2>nul
if errorlevel 1 (
  echo Copie dans "%CommonProgramFiles%\VST3" refusee : relancez ce script avec "Executer en tant qu'administrateur",
  echo ou copiez vous-meme le dossier VST3\Fantomine.vst3.
) else (
  echo Installe dans : %CommonProgramFiles%\VST3\Fantomine.vst3  ^(Reaper : Re-scan des plugins^)
)
echo.
pause
exit /b 0

:findvs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 0
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR exit /b 0
set "PATH=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd;%PATH%"
exit /b 0

:fail
echo.
echo La compilation a echoue : voir les messages ci-dessus.
pause
exit /b 1
