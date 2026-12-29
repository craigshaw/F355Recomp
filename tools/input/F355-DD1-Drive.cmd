@echo off
setlocal
echo F355   /   DD1 driving forces   /   Road and kerb detail
echo Feedback starts automatically when driving. Check gain in Steering wheel.
echo Output can reach full force. Keep base force low.
echo Keep the hardware stop in reach. Stop immediately for unexpected motion.
echo Centre the wheel and release pedals and paddles at startup.
echo F5 toggles feedback and pedals. F10 opens Settings to change your tune.
echo Increase gradually. Zero gain stops output. Red CLIP indicates lost detail.
set "F355_DD1_DRIVE=1"
start "" /D "%~dp0." "%~dp0F355-DD1-Drive.exe"
