@echo off
rem n64toWii: builds your games for the Wii. Put this file in the folder with
rem your N64 ROMs and double-click it. Needs Docker Desktop:
rem https://www.docker.com/products/docker-desktop/
rem Double-click it again later to update everything.
setlocal
cd /d "%~dp0"
where docker >nul 2>nul
if errorlevel 1 (
  echo Docker Desktop is not installed. Get it here, start it once, then run this again:
  echo   https://www.docker.com/products/docker-desktop/
  goto end
)
docker info >nul 2>nul
if errorlevel 1 (
  echo Docker Desktop is not running. Start it, wait until it says it is running, then run this again.
  goto end
)
echo Building the games whose ROMs are in this folder. The first time takes up to an hour or more.
echo.
docker run --rm --pull always -v n64towii:/work -v "%cd%:/roms" ghcr.io/phenoz/n64towii
if errorlevel 1 (
  echo.
  echo Something went wrong: see the messages above, and the "logs" folder here.
) else (
  echo.
  echo Copy everything inside the "sd-card" folder to your SD card.
)
:end
echo.
pause
