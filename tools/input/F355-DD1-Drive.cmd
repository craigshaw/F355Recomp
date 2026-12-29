@echo off
setlocal
echo F355   /   DD1 driving forces   /   Road and kerb detail
echo Starts disarmed. Check saved gain before arming. Default is 5%%.
echo Output can reach full force. Keep base force low.
echo Keep the hardware stop in reach. Stop immediately for unexpected motion.
echo On the stationary grid, centre the wheel and release pedals and paddles.
echo Ctrl+F7 arms at zero or disarms. F8 locks feedback off until exit.
echo F6 selects Gain, Road, Kerb, Impact or Damping. [ and ] adjust by 5. Ctrl for 1.
echo F5 toggles feedback and pedals. F10 opens Settings to save your tune.
echo Increase gradually. Zero gain disarms. Red CLIP indicates lost detail.
set "F355_DD1_DRIVE=1"
start "" /D "%~dp0." "%~dp0F355-DD1-Drive.exe"
