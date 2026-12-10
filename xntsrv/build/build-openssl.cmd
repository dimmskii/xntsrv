@echo off
rem Builds OpenSSL statically with MSVC, for the XNTsrv tools' encrypted routes
rem (xntsrv-service links it in), from the openssl\ folder of this repository
rem into PREFIX (include\ and lib\), for CMake's XNTSRV_OPENSSL=PREFIX.  Only
rem libcrypto and libssl: no programs, tests or documentation.  no-shared also
rem gives the static C runtime (/MT) the tools use.
rem
rem   xntsrv\build\build-openssl.cmd PREFIX [jobs]
rem
rem Needs Perl (Strawberry Perl), NASM on PATH, and jom or nmake.  Run from the
rem repository root.
rem
rem SPDX-License-Identifier: MIT
setlocal enabledelayedexpansion

set "PREFIX=%~f1"
set JOBS=%2
if "%PREFIX%"=="" (echo usage: build-openssl.cmd PREFIX [jobs] & exit /b 2)
if "%JOBS%"=="" set JOBS=4

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio with the C++ tools was not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

set "SRC=%CD%\openssl"
set "BUILD=%TEMP%\xntsrv-openssl-build"
if exist "%BUILD%" rmdir /s /q "%BUILD%"
mkdir "%BUILD%" || exit /b 1
cd /d "%BUILD%"
perl.exe "%SRC%\Configure" VC-WIN64A no-shared no-tests no-docs no-apps no-module no-engine no-dso no-legacy no-quic no-async --prefix="%PREFIX%" --openssldir="%PREFIX%\ssl" --libdir=lib || exit /b 1
rem Parallel compilers share one debug-information file (ossl_static.pdb):
rem /FS lets them, through the CL variable cl.exe reads.
set CL=/FS
set MAKE=nmake.exe
where jom.exe >nul 2>nul && set MAKE=jom.exe /J%JOBS%
%MAKE% build_libs || exit /b 1
nmake.exe install_dev || exit /b 1
echo build-openssl.cmd: OpenSSL in %PREFIX%
