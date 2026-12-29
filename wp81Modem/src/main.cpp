// wp81Modem: prints the state of the modem of a Windows Phone 8.1 device, and of the mobile network.
// See README.md, and content/drivers/qcqmux8930.md of the Lumia520 project for the messages.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qmi.h"
#include "stop.h"

enum { EXIT_OK = 0, EXIT_USAGE = 1, EXIT_MODEM = 2, EXIT_NO_NETWORK = 3 };

static const BYTE SERVICE_DMS = 2;      // device management
static const BYTE SERVICE_NAS = 3;      // network access

struct Options {
    bool modeOnly, cells, hide, verbose;
};

static WORD Word(const BYTE* p) { return (WORD)(p[0] | p[1] << 8); }
static DWORD Dword(const BYTE* p) { return p[0] | p[1] << 8 | p[2] << 16 | (DWORD)p[3] << 24; }

template <size_t N> static const char* Name(const char* const (&names)[N], DWORD value)
{
    return value < N ? names[value] : "unknown";
}

static const char* const MODES[] = { "online", "low power", "factory test", "offline", "resetting", "shutting down",
    "persistent low power", "mode-only low power" };
static const char* const REGISTRATIONS[] = { "not registered", "registered", "not registered, searching",
    "registration denied", "unknown" };
static const char* const ATTACHED[] = { "unknown", "attached", "detached" };
static const char* const SERVICES[] = { "none", "limited", "available", "limited regional", "power save" };

static const char* RadioName(BYTE radio)
{
    switch (radio) {
    case 0: return "none";
    case 4: return "GSM";
    case 5: return "UMTS";
    case 8: return "LTE";
    }
    return "unknown";
}

static const char* BandName(WORD band)
{
    switch (band) {
    case 43: return "GSM 850";
    case 44: return "GSM 900 (extended)";
    case 45: return "GSM 900";
    case 46: return "GSM 900 (railways)";
    case 47: return "GSM 1800";
    case 48: return "GSM 1900";
    case 80: return "WCDMA 2100";
    case 81: return "WCDMA 1900";
    case 82: return "WCDMA 1800";
    case 83: return "WCDMA 1700";
    case 84: return "WCDMA 850";
    case 87: return "WCDMA 900";
    }
    return NULL;
}

// Frequency received by the phone in MHz, 0 = unknown
static double Frequency(WORD band, WORD channel)
{
    switch (band) {
    case 80:
    case 81:
    case 84: return channel / 5.0;
    case 87: return 340 + channel / 5.0;
    }
    return 0;
}

// Text of the modem: only the ASCII characters, 0xFF is the filling of the network codes
static void PrintText(const BYTE* text, DWORD size)
{
    for (DWORD i = 0; i < size && text[i]; i++)
        if (text[i] >= 0x20 && text[i] < 0x7F)
            putchar(text[i]);
}

static void PrintHex(const char* label, DWORD value, int digits, bool hide)
{
    if (hide)
        printf("%shidden", label);
    else
        printf("%s0x%0*lX", label, digits, value);
}

static bool Get(QmiClient& client, WORD message, const char* name)
{
    DWORD error = client.Get(message, name);
    if (error)
        fprintf(stderr, "%s: %s (%lu)\n", name, error == ERROR_TIMEOUT ? "no answer of the modem"
            : error == ERROR_NOT_SUPPORTED ? "refused by the modem" : "error", error);
    return !error;
}

static bool ShowMode(QmiClient& dms)
{
    if (!Get(dms, 0x002D, "GET_OPERATING_MODE"))
        return false;
    const BYTE* mode = dms.Find(0x01, 1);
    if (mode)
        printf("Mode         : %s (%u)\n", Name(MODES, *mode), *mode);
    return mode != NULL;
}

// The start is the same for GSM and WCDMA. Each field starts with a byte: 1 = valid
static void ShowSystem(const char* radio, const BYTE* status, const BYTE* info, const Options& options)
{
    if (!status || !status[0])
        return;
    printf("%-13s: service %s", radio, Name(SERVICES, status[0]));
    if (info) {
        if (info[4])
            printf(", roaming %s", info[5] ? "yes" : "no");
        if (info[6] && info[7])
            printf(", forbidden network");
        if (info[19]) {
            printf(", network ");
            PrintText(info + 20, 3);
            printf("-");
            PrintText(info + 23, 3);
        }
        if (info[8])
            PrintHex(", LAC ", Word(info + 9), 4, options.hide);
        if (info[11])
            PrintHex(", cell ", Dword(info + 12), 8, options.hide);
        if (info[16])
            printf(", registration rejected (cause %u)", info[18]);
    }
    printf("\n");
}

static void ShowCells(QmiClient& nas, const Options& options)
{
    if (!Get(nas, 0x0043, "GET_CELL_LOCATION_INFO"))
        return;
    DWORD size = 0, shown = 0;
    // UMTS: cell id (2), network (3), LAC (2), channel (2), scrambling code (2), RSCP (2), Ec/Io (2),
    // number of neighbours, then for each: channel, scrambling code, RSCP, Ec/Io (2 bytes each)
    const BYTE* umts = nas.Find(0x11, 16, &size);
    if (umts) {
        printf("UMTS cells   :  channel  code  power (dBm)\n");
        for (DWORD i = 0, p = 7; i <= umts[15] && p + 8 <= size; i++, p = 16 + (i - 1) * 8, shown++) {
            printf("  %-11s:  %7u  ", i ? "neighbour" : "current", Word(umts + p));
            if (options.hide)
                printf("   -");
            else
                printf("%4u", Word(umts + p + 2));
            printf("  %11d\n", (short)Word(umts + p + 4));
        }
    }
    // GSM: cell id (4), network (3), LAC (2), channel (2), BSIC, timing advance (4), level (2), number of neighbours,
    // then for each: cell id (4), network (3), LAC (2), channel (2), BSIC, level (2)
    const BYTE* gsm = nas.Find(0x10, 19, &size);
    if (gsm) {
        printf("GSM cells    :  channel  BSIC  level (0 to 63)\n");
        for (DWORD i = 0, p = 0; i <= gsm[18] && p + 14 <= size; i++, p = 19 + (i - 1) * 14, shown++) {
            printf("  %-11s:  %7u  ", i ? "neighbour" : "current", Word(gsm + p + 9));
            if (options.hide)
                printf("   -");
            else
                printf("%4u", gsm[p + 11]);
            printf("  %15u\n", Word(gsm + p + (i ? 12 : 16)));
        }
    }
    if (!shown)
        printf("Cells        : none\n");
}

// Returns an exit code
static int ShowNetwork(QmiClient& nas, const Options& options)
{
    if (!Get(nas, 0x0024, "GET_SERVING_SYSTEM"))
        return EXIT_MODEM;
    DWORD size = 0;
    const BYTE* serving = nas.Find(0x01, 5, &size);
    if (!serving)
        return EXIT_MODEM;
    printf("Registration : %s\n", Name(REGISTRATIONS, serving[0]));
    printf("Voice, data  : %s, %s\n", Name(ATTACHED, serving[1]), Name(ATTACHED, serving[2]));
    printf("Radio        : ");
    if (!serving[4])
        printf("none");
    for (DWORD i = 0; i < serving[4] && 5 + i < size; i++)
        printf("%s%s", i ? ", " : "", RadioName(serving[5 + i]));
    printf("\n");
    const BYTE* network = nas.Find(0x12, 5, &size);
    if (network) {
        printf("Network      : %03u-%02u", Word(network), Word(network + 2));
        if (network[4] && size > 5) {
            printf(" ");
            PrintText(network + 5, min((DWORD)network[4], size - 5));
        }
        printf("\n");
    }

    int exitCode = EXIT_NO_NETWORK;
    if (Get(nas, 0x004D, "GET_SYS_INFO")) {
        const BYTE* gsm = nas.Find(0x12, 3);
        const BYTE* wcdma = nas.Find(0x13, 3);
        ShowSystem("GSM", gsm, nas.Find(0x17, 26), options);
        ShowSystem("WCDMA", wcdma, nas.Find(0x18, 26), options);
        if ((gsm && gsm[0]) || (wcdma && wcdma[0]))
            exitCode = EXIT_OK;
        else
            printf("Service      : none\n");
    }
    else
        exitCode = EXIT_MODEM;

    // The next ones are details: the modem can refuse them without a network
    if (Get(nas, 0x0031, "GET_RF_BAND_INFO")) {
        const BYTE* bands = nas.Find(0x01, 1, &size);
        for (DWORD i = 0, p = 1; bands && i < bands[0] && p + 5 <= size; i++, p += 5) {
            WORD band = Word(bands + p + 1), channel = Word(bands + p + 3);
            const char* name = BandName(band);
            if (name)
                printf("Band         : %s", name);
            else
                printf("Band         : %u", band);
            printf(", channel %u", channel);
            double frequency = Frequency(band, channel);
            if (frequency > 0)
                printf(" (%.1f MHz)", frequency);
            printf("\n");
        }
    }
    if (Get(nas, 0x004F, "GET_SIG_INFO")) {
        const BYTE* gsm = nas.Find(0x12, 1);
        const BYTE* wcdma = nas.Find(0x13, 3);
        if (gsm)
            printf("Signal       : %d dBm\n", (signed char)gsm[0]);
        if (wcdma)
            printf("Signal       : %d dBm, Ec/Io %.1f dB\n", (signed char)wcdma[0], (short)Word(wcdma + 1) * -0.5);
    }
    if (options.cells)
        ShowCells(nas, options);
    return exitCode;
}

static bool Connect(QmiClient& client, BYTE service, const char* name, bool verbose)
{
    DWORD error = client.Open(service, verbose);
    if (error)
        fprintf(stderr, "Can't open the %s service of the modem: error %lu\n", name, error);
    return !error;
}

static int Usage()
{
    fprintf(stderr,
        "Usage: wp81Modem [options]\n"
        "  -m           only show the operating mode of the modem\n"
        "  -c           also show the cells received\n"
        "  -p           private: hide the values that can reveal where the phone is\n"
        "  -n <count>   number of readings, 0 = no limit (default 1)\n"
        "  -i <s>       pause between two readings, 0 to 86400 (default 5)\n"
        "  -v           show the messages exchanged with the modem. Not with -p\n"
        "Ctrl+C or Enter stops the tool.\n"
        "Exit code: 0 = ok, 1 = bad arguments, 2 = modem error, 3 = no network found\n");
    return EXIT_USAGE;
}

static bool ParseNumber(const char* text, DWORD min, DWORD max, DWORD* value)
{
    if (!text || *text < '0' || *text > '9')
        return false;
    char* end;
    unsigned long v = strtoul(text, &end, 10);
    if (*end || v < min || v > max)
        return false;
    *value = v;
    return true;
}

int main(int argc, char** argv)
{
    DWORD count = 1, interval = 5;
    Options options = {};

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        const char* next = i + 1 < argc ? argv[i + 1] : NULL;
        bool ok = true;
        if (!strcmp(a, "-m")) options.modeOnly = true;
        else if (!strcmp(a, "-c")) options.cells = true;
        else if (!strcmp(a, "-p")) options.hide = true;
        else if (!strcmp(a, "-v")) options.verbose = true;
        else if (!strcmp(a, "-n")) { ok = ParseNumber(next, 0, 0xFFFFFFFF, &count); i++; }
        else if (!strcmp(a, "-i")) { ok = ParseNumber(next, 0, 86400, &interval); i++; }
        else ok = false;
        if (!ok)
            return Usage();
    }
    if (options.hide && options.verbose)    // the messages contain the values to hide
        return Usage();

    setvbuf(stdout, NULL, _IONBF, 0);
    WatchInput();
    QmiClient dms, nas;
    if (!Connect(dms, SERVICE_DMS, "DMS", options.verbose))
        return EXIT_MODEM;
    if (!options.modeOnly && !Connect(nas, SERVICE_NAS, "NAS", options.verbose))
        return EXIT_MODEM;

    int exitCode = EXIT_OK;
    for (DWORD n = 0; count == 0 || n < count; n++) {
        if (n && !Pause(interval * 1000))
            break;
        if (n)
            printf("\n");
        SYSTEMTIME t = {};
        GetSystemTime(&t);
        printf("Time         : %04d-%02d-%02dT%02d:%02d:%02dZ\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        // The exit code is the one of the last reading
        exitCode = ShowMode(dms) ? EXIT_OK : EXIT_MODEM;
        if (exitCode == EXIT_OK && !options.modeOnly)
            exitCode = ShowNetwork(nas, options);
        if (exitCode == EXIT_MODEM)
            break;
    }
    return exitCode;
}
