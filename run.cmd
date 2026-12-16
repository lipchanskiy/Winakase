@echo off
rem Run winakase-shell against an Omarchy checkout. Extra args pass through (e.g. --exit-after 15, --restage).
set PATH=C:\Qt\6.12.1\msvc2022_64\bin;%PATH%
if "%WINAKASE_OMARCHY_SRC%"=="" set WINAKASE_OMARCHY_SRC=%~dp0vendor\omarchy
build\winakase-shell.exe %*
rem 3: another shell is running, and its hidden windows are its own business.
if errorlevel 3 if not errorlevel 4 exit /b 3
rem Safety net: whatever ended the shell, show any window it left hidden and put tiled
rem windows back where they were.
build\winakase-shell.exe --restore >nul
