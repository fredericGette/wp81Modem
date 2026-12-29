#pragma once
#include <windows.h>

// Windows Phone has no console: Ctrl+C never reaches a program started from SSH. But wp81Sshd sends an empty line to its
// input, as the Enter key does. So the tool stops when it receives a line.
void WatchInput();
bool Stopped();
// Waits for an event. Returns WAIT_OBJECT_0, WAIT_TIMEOUT, or WAIT_OBJECT_0 + 1 when the tool must stop.
DWORD WaitOrStop(HANDLE event, DWORD timeout);
// Returns false when the tool must stop
bool Pause(DWORD duration);
