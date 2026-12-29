#include "stop.h"

// Exported by the system, but hidden by the headers in a phone build
extern "C" {
__declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD);
__declspec(dllimport) BOOL __stdcall PeekNamedPipe(HANDLE, LPVOID, DWORD, LPDWORD, LPDWORD, LPDWORD);
__declspec(dllimport) HANDLE __stdcall CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
}

static HANDLE g_stop = NULL;

static DWORD WINAPI InputThread(LPVOID parameter)
{
    HANDLE input = (HANDLE)parameter;
    for (;;) {
        // Only read what is available: a pending read could block the end of the process.
        // The end of the input (a command without input, for example) doesn't stop the tool.
        DWORD available = 0;
        if (!PeekNamedPipe(input, NULL, 0, NULL, &available, NULL))
            return 0;
        for (; available; available--) {
            char c;
            DWORD read = 0;
            if (!ReadFile(input, &c, 1, &read, NULL) || !read)
                return 0;
            if (c == '\n') {
                SetEvent(g_stop);
                return 0;
            }
        }
        SleepEx(100, FALSE);
    }
}

void WatchInput()
{
    g_stop = CreateEventExW(NULL, NULL, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS);
    HANDLE input = GetStdHandle((DWORD)-10);    // STD_INPUT_HANDLE
    if (!g_stop || !input || input == INVALID_HANDLE_VALUE)
        return;
    HANDLE thread = CreateThread(NULL, 0, InputThread, input, 0, NULL);
    if (thread)
        CloseHandle(thread);
}

bool Stopped()
{
    return g_stop && WaitForSingleObjectEx(g_stop, 0, FALSE) == WAIT_OBJECT_0;
}

DWORD WaitOrStop(HANDLE event, DWORD timeout)
{
    HANDLE handles[] = { event, g_stop };
    return WaitForMultipleObjectsEx(g_stop ? 2 : 1, handles, FALSE, timeout, FALSE);
}

bool Pause(DWORD duration)
{
    if (!g_stop) {
        SleepEx(duration, FALSE);
        return true;
    }
    return WaitForSingleObjectEx(g_stop, duration, FALSE) != WAIT_OBJECT_0;
}
