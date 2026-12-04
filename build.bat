@echo off
setlocal
set GCC=C:\Users\nikik\Downloads\w64devkit\bin\gcc.exe
if not exist "%GCC%" set GCC=gcc

"%GCC%" -std=c11 -O2 -Wall -Wextra -Isrc -Ivendor\raylib ^
  src\value.c src\lexer.c src\ast.c src\parser.c src\compiler.c ^
  src\vm.c src\builtins.c src\gfx.c src\main.c ^
  -Lvendor\raylib -lraylib -lopengl32 -lgdi32 -lwinmm -lshell32 -lm ^
  -o iskra.exe

if errorlevel 1 (
  echo Build failed.
  exit /b 1
)
echo Built iskra.exe
