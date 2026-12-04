@echo off
if "%~1"=="" (
  iskra.exe
) else (
  iskra.exe %*
)
