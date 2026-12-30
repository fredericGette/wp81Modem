# wp81Modem

A command-line tool for Windows Phone 8.1 (ARM32) that prints the state of the modem and of the mobile network: operating mode, registration, network, band, signal, cells and operators received, temperatures, model, firmware and IMEI.

It asks the modem directly, with QMI messages, through the Qualcomm driver of the phone (`qcqmux8930.sys`). It only sends requests that read a value: it never starts a registration, and never changes a setting. A network scan only starts with the option `-s`. It works without a SIM card.

Tested on a Lumia 520 without a SIM card, from [wp81Sshd](https://github.com/fredericGette/wp81Sshd) (LocalSystem).

## Usage

```
wp81Modem [options]
```

| Option | Description |
|---|---|
| `-m` | Only show the operating mode of the modem, not the network. Can be used with `-d`, `-t` and `-s` |
| `-d` | Also show the model, the firmware, the IMEI and the bands of the modem |
| `-t` | Also show the temperatures measured by the modem |
| `-c` | Also show the cells received |
| `-s` | Also search the operators received (network scan). It took 39 s on a Lumia 520 |
| `-p` | Private: hide the IMEI, the cell id, the LAC and the codes of the cells |
| `-n <count>` | Number of readings, 0 = no limit. Default 1 |
| `-i <s>` | Pause between two readings, in seconds: 0 to 86400, default 5 |
| `-v` | Show the messages exchanged with the modem, on the error output. Not with `-p` |

Ctrl+C or Enter stops the tool. Windows Phone has no console, so a program started from SSH never receives Ctrl+C: [wp81Sshd](https://github.com/fredericGette/wp81Sshd) sends it an empty line instead, and the tool stops when it receives a line. In a session without terminal (`ssh <phone-ip> "command"`), Ctrl+C only stops the SSH client of the PC: use `ssh -t`.

| Exit code | Meaning |
|---|---|
| 0 | OK |
| 1 | Bad arguments |
| 2 | Error of the modem or of its driver |
| 3 | No network found (for the last reading when `-n` isn't 1), or tool stopped during a request |

> The cell id, the LAC and the codes of the cells can reveal where the phone is, and the IMEI identifies the phone. Use `-p` before publishing a result.

### Example

Without a SIM card:

```
> wp81Modem.exe -p -c
Time         : 2026-12-29T21:48:54Z
Mode         : online (0)
Registration : not registered, searching
Voice, data  : detached, detached
Radio        : UMTS
Network      : 208-20
WCDMA        : service limited, roaming yes, network 208-20, LAC hidden, cell hidden
Band         : WCDMA 900, channel 2950 (930.0 MHz)
Signal       : -103 dBm, Ec/Io -9.0 dB
UMTS cells   :  channel  code  power (dBm)  Ec/Io (dB)
  current    :     2950     -         -101        -5.5
  neighbour  :     2950     -          -97        -7.0
  neighbour  :     2950     -         -100        -9.0
```

(6 other neighbours not shown)

- **Mode**: `online` is the normal mode. It doesn't mean that the phone is registered.
- **Service**: `limited` = the phone receives a cell, but isn't allowed to use it normally. It's the case without a SIM card.
- **Network**: country code and operator code (208 = France).
- **Code**: scrambling code of a UMTS cell, BSIC of a GSM cell.
- **Ec/Io**: quality of a cell, the part of the received power that comes from it. The closest to 0 is the best.
- **Frequency**: the one received by the phone, calculated from the channel for the WCDMA bands 2100, 1900, 900 and 850.

```
> wp81Modem.exe -p -m -d -t -s
Manufacturer : Nokia
Model        : N520
Firmware     : M8930B-AAAANAZM-2.0.242037  1  [Apr 15 2014 05:00:00]
Hardware     : FF00
IMEI         : hidden
Maximum rate : 21.1 Mbit/s down, 5.7 Mbit/s up
Bands        : GSM 850, GSM 900, GSM 1800, GSM 1900, WCDMA 2100, WCDMA 900
Time         : 2026-12-29T21:48:57Z
Mode         : online (0)
Temperature  : pa 70 C
Temperature  : pa_1 85 C
Scan         : in progress, about 1 minute
Operators    : 3
  208-01   UMTS     Orange
  208-15   UMTS     Free
  208-20   UMTS     BYTEL, current
```

- **Temperature**: `pa` and `pa_1` are the power amplifiers of the radio. The driver `qcxoadc8930.sys` gives about the same values in °C for `PA_THERM` and `PA_THERM1`. But they look too high for a phone that doesn't transmit: at the same time, the battery was at 24 °C and the power chip at 30 °C. Don't trust them as real temperatures.
- **Operators**: two scans can give different lists when the signal is weak. Another scan, a few minutes before, also found SFR.

## Not certain

- The unit of Ec/Io in the list of the cells: the modem gives an integer, and 0.5 dB is deduced. With this unit, the power of the current cell and its Ec/Io give a total power close to the one measured (2 to 9 dB away in 5 samples, 7 to 16 dB with a unit of 1 dB).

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
   With `-t`, also TS (0x17, temperature sensors).
2. Gets a client id from the modem (IOCTL `0x12410`). The driver gives it back when the tool ends.
3. Writes a request with `WriteFile`, and reads the answer with `ReadFile`. Each step has a timeout of 5 s.

| Service | Message | Name |
|---|---|---|
| DMS | 0x002D | GET_OPERATING_MODE |
| DMS | 0x0020, 0x0021, 0x0022, 0x0023, 0x002C, 0x0025, 0x0045 | Capabilities, manufacturer, model, firmware, hardware, serial numbers (IMEI), bands (`-d`) |
| NAS | 0x0024 | GET_SERVING_SYSTEM |
| NAS | 0x004D | GET_SYS_INFO |
| NAS | 0x0031 | GET_RF_BAND_INFO |
| NAS | 0x004F | GET_SIG_INFO |
| NAS | 0x0043 | GET_CELL_LOCATION_INFO (`-c`) |
| NAS | 0x0021 | NETWORK_SCAN (`-s`) |
| TS | 0x0020 | GET_SENSOR_LIST (`-t`) |
| TS | 0x0021 | REGISTER_NOTIFICATION_TEMP (`-t`): the modem sends the temperature in the indication 0x0022 |

The driver and the messages are described in the page of [Qcqmux8930.sys](https://github.com/fredericGette/Lumia520/blob/main/content/drivers/qcqmux8930.md).
