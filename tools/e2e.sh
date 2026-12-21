#!/bin/sh
# Runs a PowerShell snippet on the Windows host with tools/e2e.ps1 loaded.
# Usage: tools/e2e.sh '<powershell>'
cd /mnt/c/dev/mistyshot && powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". .\\tools\\e2e.ps1; $1"
