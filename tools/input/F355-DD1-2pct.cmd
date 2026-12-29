@echo off
setlocal
echo F355 - DD1 stationary test. One 2%% DirectInput pulse for 40 ms.
echo Ten times the original command. Actual torque and direction are unknown.
echo Check the base force limit before launch. Do not increase it for this test.
echo Keep hands and other people clear of the wheel. Have a physical stop ready.
echo Stay at 0 km/h on the live grid with the wheel centred and pedals released.
echo Tap Ctrl+F7 and release. Wait for the 2%% prompt before pressing F6 once.
echo F8 locks output off. Use the physical stop for any unexpected motion.
"%SystemRoot%\System32\choice.exe" /C YN /N /M "Ready to launch? Y to continue or N to exit. "
if not "%errorlevel%"=="1" exit /b 1
set "F355_DD1_MINIMUM=2pct"
start "" "%~dp0F355-DD1-Step.exe"
