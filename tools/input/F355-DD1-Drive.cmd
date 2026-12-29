@echo off
setlocal
echo F355   /   DD1 driving forces   /   Road and kerb detail
echo Starts disarmed at 5%% gain. Output can reach full force. Keep base force low.
echo Keep the hardware stop in reach. Stop immediately for unexpected motion.
echo On the stationary grid, centre the wheel and release pedals and paddles.
echo Ctrl+F7 arms at zero or disarms. F8 locks feedback off until exit.
echo F6 selects Gain, Road, Kerb, Impact or Damping. [ and ] adjust by 5. Ctrl for 1.
echo Road and Kerb start at 50%%. Set either to zero to compare.
echo Increase gradually. Zero gain disarms. Red CLIP indicates lost detail.
set "F355_DD1_DRIVE=1"
start "" /D "%~dp0." "%~dp0F355-DD1-Drive.exe"
