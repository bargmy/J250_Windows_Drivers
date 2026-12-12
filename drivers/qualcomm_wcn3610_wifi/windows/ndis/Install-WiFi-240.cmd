@echo off
setlocal
pnputil.exe -i -a "%~dp0J250fWifi.inf"
set install=%errorlevel%
if not "%install%"=="0" if not "%install%"=="3010" goto failed
set "adapter=HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0000"
reg query "%adapter%" /v DriverVersion | findstr /L "0.0.0.240" >nul || goto failed
reg query "%adapter%" /v NetworkAddress || goto failed
sc.exe config J250fWifi start= demand || goto failed
echo Build 240 installed. Restart Windows once.
pause
exit /b 0
:failed
echo Upgrade incomplete. Leave this window open.
pause
exit /b 1




