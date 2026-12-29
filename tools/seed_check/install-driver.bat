@echo off
rem Espressif's own way to install the USB JTAG driver:
rem docs.espressif.com, ESP32-P4, Configure Built-in JTAG Interface
powershell -NoProfile -Command "Invoke-WebRequest 'https://dl.espressif.com/dl/idf-env/idf-env.exe' -OutFile \"$env:TEMP\idf-env.exe\"; Start-Process -Wait -Verb RunAs \"$env:TEMP\idf-env.exe\" -ArgumentList 'driver','install','--espressif'"
pause
