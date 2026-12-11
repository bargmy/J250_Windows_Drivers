@echo off
setlocal
cd /d "%~dp0"
set "Report=%USERPROFILE%\Desktop\J250f-Audio-Install.log"
call :install >"%Report%" 2>&1
type "%Report%"
pause
exit /b

:install
wmic path Win32_PnPEntity get PNPDeviceID | findstr /i /l "ACPI\SAM2502" >nul
if errorlevel 1 (
    echo The audio DSP ACPI device is missing. Boot the matching Project Mu firmware.
    exit /b 1
)
certutil -addstore Root HienoB-Driver-Test.cer || exit /b 1
certutil -addstore TrustedPublisher HienoB-Driver-Test.cer || exit /b 1
pnputil -i -a J250fAudioTransport.inf || exit /b 1
wmic path Win32_PnPEntity where "PNPDeviceID like 'ACPI%%SAM2502%%'" get Name,ConfigManagerErrorCode
sc start AudioEndpointBuilder
sc start Audiosrv
sc query AudioEndpointBuilder
sc query Audiosrv
