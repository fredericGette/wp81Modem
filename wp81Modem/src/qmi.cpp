// QMI requests to the modem.
// See content/drivers/qcqmux8930.md and content/libraries/qccium8930.md of the Lumia520 project.
#include "qmi.h"
#include <stdio.h>

// Exported by the system, but hidden by the headers in a phone build
extern "C" {
__declspec(dllimport) HANDLE __stdcall CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL __stdcall DeviceIoControl(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
__declspec(dllimport) BOOL __stdcall GetOverlappedResult(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
__declspec(dllimport) BOOL __stdcall CancelIoEx(HANDLE, LPOVERLAPPED);
}

static const DWORD IOCTL_QMUX_GET_CLIENT_ID = 0x12410;
static const DWORD TIMEOUT = 5000;
static const DWORD HEADER_SIZE = 7;     // control flags, transaction (2), message (2), length of the TLVs (2)
static const BYTE CONTROL_RESPONSE = 2;
static const BYTE TLV_RESULT = 2;

static WORD Word(const BYTE* p)
{
    return (WORD)(p[0] | p[1] << 8);
}

static void Dump(const char* title, const BYTE* data, DWORD size)
{
    fprintf(stderr, "  %s:", title);
    for (DWORD i = 0; i < size; i++)
        fprintf(stderr, " %02X", data[i]);
    fprintf(stderr, "\n");
}

// Waits for the end of an overlapped operation, and cancels it after the timeout
DWORD QmiClient::Finish(OVERLAPPED* overlapped, BOOL done, DWORD* transferred, DWORD timeout)
{
    bool cancelled = false;
    if (!done) {
        DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING)
            return error;
        if (WaitForSingleObjectEx(m_event, timeout, FALSE) != WAIT_OBJECT_0) {
            CancelIoEx(m_driver, overlapped);
            cancelled = true;
        }
    }
    // Always waits: the driver must not use the buffers after the return
    if (GetOverlappedResult(m_driver, overlapped, transferred, TRUE))
        return 0;
    return cancelled ? ERROR_TIMEOUT : GetLastError();
}

DWORD QmiClient::Open(BYTE service, bool verbose)
{
    Close();
    m_verbose = verbose;
    m_event = CreateEventExW(NULL, NULL, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS);
    if (!m_event)
        return GetLastError();
    m_driver = CreateFileW(L"\\\\.\\QMUX\\QmuxDevice", GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (m_driver == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        Close();
        return error;
    }
    DWORD in[2] = { service, 0 };       // service, port
    BYTE client = 0;
    DWORD transferred = 0;
    OVERLAPPED overlapped = {};
    overlapped.hEvent = m_event;
    DWORD error = Finish(&overlapped, DeviceIoControl(m_driver, IOCTL_QMUX_GET_CLIENT_ID, in, sizeof(in),
        &client, sizeof(client), NULL, &overlapped), &transferred, TIMEOUT);
    if (error)
        Close();
    return error;
}

void QmiClient::Close()
{
    if (m_driver != INVALID_HANDLE_VALUE)
        CloseHandle(m_driver);
    if (m_event)
        CloseHandle(m_event);
    m_driver = INVALID_HANDLE_VALUE;
    m_event = NULL;
    m_size = 0;
}

DWORD QmiClient::Get(WORD message, const char* name)
{
    m_size = 0;
    if (++m_transaction == 0)
        m_transaction = 1;
    BYTE request[HEADER_SIZE] = { 0, m_transaction, 0, (BYTE)message, (BYTE)(message >> 8), 0, 0 };
    if (m_verbose) {
        fprintf(stderr, "%s (0x%04X)\n", name, message);
        Dump("request", request, sizeof(request));
    }
    DWORD transferred = 0;
    OVERLAPPED overlapped = {};
    overlapped.hEvent = m_event;
    DWORD error = Finish(&overlapped, WriteFile(m_driver, request, sizeof(request), NULL, &overlapped),
        &transferred, TIMEOUT);

    ULONGLONG end = GetTickCount64() + TIMEOUT;
    while (!error) {
        ULONGLONG now = GetTickCount64();
        if (now >= end) {
            error = ERROR_TIMEOUT;
            break;
        }
        OVERLAPPED read = {};
        read.hEvent = m_event;
        error = Finish(&read, ReadFile(m_driver, m_answer, sizeof(m_answer), NULL, &read), &transferred, (DWORD)(end - now));
        if (error)
            break;
        // Skips the indications, and the late answer of a previous request
        if (transferred < HEADER_SIZE || m_answer[0] != CONTROL_RESPONSE || Word(m_answer + 1) != m_transaction
            || Word(m_answer + 3) != message)
            continue;
        if (m_verbose)
            Dump("answer ", m_answer, transferred);
        m_size = transferred;
        const BYTE* result = Find(TLV_RESULT, 4);
        if (!result)
            error = ERROR_INVALID_DATA;
        else if (Word(result)) {
            if (m_verbose)
                fprintf(stderr, "  refused by the modem: QMI error 0x%04X\n", Word(result + 2));
            error = ERROR_NOT_SUPPORTED;
        }
        break;
    }
    if (error) {
        m_size = 0;
        if (m_verbose)
            fprintf(stderr, "  error %lu\n", error);
    }
    return error;
}

const BYTE* QmiClient::Find(BYTE type, DWORD minSize, DWORD* size) const
{
    for (DWORD p = HEADER_SIZE; p + 3 <= m_size; ) {
        DWORD length = Word(m_answer + p + 1);
        if (length > m_size - p - 3)
            return NULL;
        if (m_answer[p] == type) {
            if (length < minSize)
                return NULL;
            if (size)
                *size = length;
            return m_answer + p + 3;
        }
        p += 3 + length;
    }
    return NULL;
}
