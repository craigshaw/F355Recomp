@echo off
setlocal
echo F355 - DD1 stationary test. One 40 ms pulse only. Do not drive.
echo Power off before removing the Torque Key. Keep clear during calibration.
echo Confirm reduced torque mode, low FF and a physical stop within reach.
echo At rest on the grid, centre steering and release both pedals.
echo Ctrl+F7 arms at zero. Wait for the armed message. F6 requests one pulse.
echo F8 locks output off. Use the physical stop for unexpected movement.
"%SystemRoot%\System32\choice.exe" /C YN /N /M "Ready to launch the game? Y to continue or N to exit. "
if not "%errorlevel%"=="1" exit /b 1
set "F355_DD1_MINIMUM=1"
start "" "%~dp0F355-DD1-Pulse.exe"
