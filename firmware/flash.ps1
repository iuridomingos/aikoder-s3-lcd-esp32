# ============================================================================
#  Grava o firmware limpo no aparelho AiKoder S3 LCD (ESP32-S3 + JD9853 + ES8311)
#  Requisitos: Python + esptool (pip install esptool)
#  Uso:  .\flash.ps1            (usa COM10)
#        .\flash.ps1 -Port COM7 (outra porta)
# ============================================================================
param([string]$Port = "COM10")

$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

Write-Host "Gravando firmware na porta $Port ..." -ForegroundColor Cyan

python -m esptool --chip esp32s3 --port $Port --baud 460800 `
    write_flash --flash_mode dio --flash_size 16MB --flash_freq 80m `
    0x0 "$here\aikoder-s3-lcd-firmware-completo-16MB.bin"

Write-Host "Concluido! O aparelho vai reiniciar no firmware limpo." -ForegroundColor Green
Write-Host "Na primeira vez, conecte no hotspot Wi-Fi que aparece e configure sua rede." -ForegroundColor Yellow
