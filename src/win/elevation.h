#pragma once

#include <windows.h>

#include <string>

// MistyShot runs elevated so its PrintScreen hook also sees keys pressed in
// games that run as administrator (Windows hides input to elevated windows
// from normal processes). It is started through a scheduled task with the
// highest run level, so neither logon nor the Start menu shortcut show UAC.
namespace misty {

bool IsElevated();

// Starts the elevated instance through the scheduled task, or with a UAC
// prompt if the task doesn't exist. Returns false if neither worked.
bool RelaunchElevated();

// Creates/replaces the "MistyShot" task for the current user (needs
// elevation). With autostart it also runs at logon.
bool InstallTask(bool autostart);
bool RemoveTask();

// Opens a file or folder as the normal (non-elevated) user through the
// desktop's Explorer, so viewers don't start as administrator.
void ShellOpen(const std::wstring& path);

}  // namespace misty
