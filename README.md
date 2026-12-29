# wp81Modem

A command-line tool for Windows Phone 8.1 (ARM32) that prints the state of the modem and of the mobile network: operating mode, registration, network, band, signal and cells received.

It asks the modem directly, with QMI messages, through the Qualcomm driver of the phone (`qcqmux8930.sys`). It only sends requests that read a value: it never starts a network scan or a registration, and never changes a setting. It works without a SIM card.

Tested on a Lumia 520 without a SIM card, from [wp81Sshd](https://github.com/fredericGette/wp81Sshd) (LocalSystem).

## Usage

```
wp81Modem [options]
```

| Option | Description |
|---|---|
| `-m` | Only show the operating mode of the modem |
| `-c` | Also show the cells received |
| `-p` | Private: hide the cell id, the LAC and the codes of the cells |
| `-n <count>` | Number of readings, 0 = no limit. Default 1 |
| `-i <s>` | Pause between two readings, in seconds: 0 to 86400, default 5 |
| `-v` | Show the messages exchanged with the modem, on the error output. Not with `-p` |

Ctrl+C or Enter stops the tool. Windows Phone has no console, so a program started from SSH never receives Ctrl+C: [wp81Sshd](https://github.com/fredericGette/wp81Sshd) sends it an empty line instead, and the tool stops when it receives a line. In a session without terminal (`ssh <phone-ip> "command"`), Ctrl+C only stops the SSH client of the PC: use `ssh -t`.

| Exit code | Meaning |
|---|---|
| 0 | OK |
| 1 | Bad arguments |
| 2 | Error of the modem or of its driver |
| 3 | No network found (for the last reading when `-n` isn't 1) |

> The cell id, the LAC and the codes of the cells can reveal where the phone is. Use `-p` before publishing a result.

### Example

Without a SIM card:

```
> wp81Modem.exe -p -c
Time         : 2026-12-29T21:35:39Z
Mode         : online (0)
Registration : not registered, searching
Voice, data  : detached, detached
Radio        : UMTS
Network      : 208-20
WCDMA        : service limited, roaming yes, network 208-20, LAC hidden, cell hidden
Band         : WCDMA 900, channel 2950 (930.0 MHz)
Signal       : -100 dBm, Ec/Io -14.0 dB
UMTS cells   :  channel  code  power (dBm)
  current    :     2950     -         -104
  neighbour  :     2950     -         -102
  neighbour  :     2950     -         -105
```

(6 other neighbours not shown)

- **Mode**: `online` is the normal mode. It doesn't mean that the phone is registered.
- **Service**: `limited` = the phone receives a cell, but isn't allowed to use it normally. It's the case without a SIM card.
- **Network**: country code and operator code (208 = France).
- **Code**: scrambling code of a UMTS cell, BSIC of a GSM cell.
- **Frequency**: the one received by the phone, calculated from the channel for the WCDMA bands 2100, 1900, 900 and 850.

## Not tested

- With a SIM card, on a registered phone.
- On a GSM (2G) network: the layout of the GSM values comes from the public QMI definitions, and was never compared with a real answer.
- On another phone than the Lumia 520.

## Build

LLVM (`clang-cl`, `lld-link`), CMake, Ninja and the Windows Phone 8.1 SDK. In `wp81Modem/`:

```
cmake --preset arm32-windows
cmake --build build
```

`wp81Modem.exe`, at the root of the repository, is a copy of the result.

## Deployment

```
scp wp81Modem.exe <phone-ip>:C:/Data/Users/Public/wp81Modem.exe
ssh <phone-ip> "C:\Data\Users\Public\wp81Modem.exe"
```

## How it works

1. Opens `\\.\QMUX\QmuxDevice`, once for each service: DMS (2, device management) and NAS (3, network access).
2. Gets a client id from the modem (IOCTL `0x12410`). The driver gives it back when the tool ends.
3. Writes a request with `WriteFile`, and reads the answer with `ReadFile`. Each step has a timeout of 5 s.

| Service | Message | Name |
|---|---|---|
| DMS | 0x002D | GET_OPERATING_MODE |
| NAS | 0x0024 | GET_SERVING_SYSTEM |
| NAS | 0x004D | GET_SYS_INFO |
| NAS | 0x0031 | GET_RF_BAND_INFO |
| NAS | 0x004F | GET_SIG_INFO |
| NAS | 0x0043 | GET_CELL_LOCATION_INFO (`-c`) |

The driver and the messages are described in the page of [Qcqmux8930.sys](https://github.com/fredericGette/Lumia520/blob/main/content/drivers/qcqmux8930.md).
