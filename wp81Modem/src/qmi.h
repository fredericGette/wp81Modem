#pragma once
#include <windows.h>

// One QMI service of the modem, reached through the driver qcqmux8930.sys.
// Only for requests without parameter: they read a value, they never change a setting.
class QmiClient {
public:
    QmiClient() : m_driver(INVALID_HANDLE_VALUE), m_event(NULL), m_transaction(0), m_verbose(false), m_size(0) {}
    ~QmiClient() { Close(); }

    // These functions return a Win32 error, 0 = ok
    DWORD Open(BYTE service, bool verbose);
    DWORD Get(WORD message, const char* name);
    // The driver gives the client id back to the modem
    void Close();

    // Value of a TLV of the last answer, NULL if it's missing or shorter than minSize
    const BYTE* Find(BYTE type, DWORD minSize, DWORD* size = NULL) const;

private:
    QmiClient(const QmiClient&);
    QmiClient& operator=(const QmiClient&);
    DWORD Finish(OVERLAPPED* overlapped, BOOL done, DWORD* transferred, DWORD timeout);

    HANDLE m_driver;
    HANDLE m_event;
    BYTE m_transaction;
    bool m_verbose;
    DWORD m_size;           // of the last answer, 0 = none
    BYTE m_answer[0x2000];  // size used by qccium8930.dll
};
