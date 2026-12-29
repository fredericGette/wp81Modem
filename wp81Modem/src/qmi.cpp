// QMI requests to the modem.
// See content/drivers/qcqmux8930.md and content/libraries/qccium8930.md of the Lumia520 project.
#include "qmi.h"
#include "stop.h"
#include <stdio.h>
#include <string.h>

// Exported by the system, but hidden by the headers in a phone build
extern "C" {
__declspec(dllimport) HANDLE __stdcall CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL __stdcall DeviceIoControl(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
__declspec(dllimport) BOOL __stdcall GetOverlappedResult(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
__declspec(dllimport) BOOL __stdcall CancelIoEx(HANDLE, LPOVERLAPPED);
}

static const DWORD IOCTL_QMUX_GET_CLIENT_ID = 0x12410;
static const DWORD HEADER_SIZE = 7;     // control flags, transaction (2), message (2), length of the TLVs (2)
static const BYTE CONTROL_RESPONSE = 2;
static const BYTE CONTROL_INDICATION = 4;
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

// Waits for the end of an overlapped operation, and cancels it after the timeout or when the tool must stop
DWORD QmiClient::Finish(OVERLAPPED* overlapped, BOOL done, DWORD* transferred, DWORD timeout)
{
    DWORD wait = WAIT_OBJECT_0;
    if (!done) {
        DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING)
            return error;
        wait = WaitOrStop(m_event, timeout);
        if (wait != WAIT_OBJECT_0)
            CancelIoEx(m_driver, overlapped);
    }
    // Always waits: the driver must not use the buffers after the return
    if (GetOverlappedResult(m_driver, overlapped, transferred, TRUE))
        return 0;
    DWORD error = GetLastError();
    return wait == WAIT_OBJECT_0 ? error : wait == WAIT_OBJECT_0 + 1 ? ERROR_CANCELLED : ERROR_TIMEOUT;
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

// Waits for an answer or an indication. The other messages are skipped, for example a late answer.
DWORD QmiClient::Receive(BYTE control, WORD message, DWORD timeout)
{
    m_size = 0;
    ULONGLONG end = GetTickCount64() + timeout;
    for (;;) {
        ULONGLONG now = GetTickCount64();
        if (now >= end)
            return ERROR_TIMEOUT;
        DWORD transferred = 0;
        OVERLAPPED overlapped = {};
        overlapped.hEvent = m_event;
        DWORD error = Finish(&overlapped, ReadFile(m_driver, m_answer, sizeof(m_answer), NULL, &overlapped),
            &transferred, (DWORD)(end - now));
        if (error)
            return error;
        if (transferred < HEADER_SIZE || m_answer[0] != control || Word(m_answer + 3) != message
            || (control == CONTROL_RESPONSE && Word(m_answer + 1) != m_transaction))
            continue;
        if (m_verbose)
            Dump(control == CONTROL_RESPONSE ? "answer " : "indication", m_answer, transferred);
        m_size = transferred;
        return 0;
    }
}

DWORD QmiClient::Get(WORD message, const char* name, const BYTE* parameters, DWORD size, DWORD timeout)
{
    m_size = 0;
    BYTE request[128];
    if (size > sizeof(request) - HEADER_SIZE)
        return ERROR_INVALID_PARAMETER;
    if (++m_transaction == 0)
        m_transaction = 1;
    const BYTE header[HEADER_SIZE] = { 0, m_transaction, 0, (BYTE)message, (BYTE)(message >> 8), (BYTE)size, 0 };
    memcpy(request, header, HEADER_SIZE);
    if (size)
        memcpy(request + HEADER_SIZE, parameters, size);
    if (m_verbose) {
        fprintf(stderr, "%s (0x%04X)\n", name, message);
        Dump("request", request, HEADER_SIZE + size);
    }
    DWORD transferred = 0;
    OVERLAPPED overlapped = {};
    overlapped.hEvent = m_event;
    DWORD error = Finish(&overlapped, WriteFile(m_driver, request, HEADER_SIZE + size, NULL, &overlapped),
        &transferred, TIMEOUT);
    if (!error)
        error = Receive(CONTROL_RESPONSE, message, timeout);
    if (!error) {
        const BYTE* result = Find(TLV_RESULT, 4);
        if (!result)
            error = ERROR_INVALID_DATA;
        else if (Word(result)) {
            if (m_verbose)
                fprintf(stderr, "  refused by the modem: QMI error 0x%04X\n", Word(result + 2));
            error = ERROR_NOT_SUPPORTED;
        }
    }
    if (error) {
        m_size = 0;
        if (m_verbose)
            fprintf(stderr, "  error %lu\n", error);
    }
    return error;
}

DWORD QmiClient::WaitIndication(WORD message)
{
    return Receive(CONTROL_INDICATION, message, TIMEOUT);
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
