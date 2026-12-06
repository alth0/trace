# GVRET protocol

The bridge implements the SavvyCAN binary subset for one Classic CAN bus.
USB serial and Wi-Fi TCP carry the same stream. The host sends `E7` to
enable capture output. Commands and their replies start with `F1` followed
by the opcode. Integers with multiple bytes are little-endian. Byte values
below are hexadecimal unless described as counts or build numbers.

## Commands

| Opcode | Request | Bridge behavior |
| --- | --- | --- |
| `00` | Send a Classic CAN frame | Valid bus 0 frames are submitted in active CAN mode. In listen-only mode they are ignored. This command has no reply. |
| `01` | Time sync | Replies with the low 32 bits of device uptime in microseconds. |
| `05` | Set bus configuration | Consumes the request. Bitrate and mode are configured at build time. |
| `06` | Read bus configuration | Reports bus 0's bitrate and flags. The flag byte is `11` in listen-only mode or `01` in active mode. Bus 1 fields are zero. |
| `07` | Read device information | Reports bridge build number 1. The other fields are zero. |
| `09` | Keepalive | Replies `F1 09 DE AD`. |
| `0C` | Count CAN buses | Replies `F1 0C 01` for one bus. |
| `0D` | Read extra bus parameters | Replies `F1 0D` followed by 15 zero bytes for the SWCAN and LIN fields. |

The parser also consumes GPIO output (`04`), single-wire mode (`08`),
system type (`0A`), and echo (`0B`) requests without acting on them.

## Frame layout

| Direction | Bytes in wire order |
| --- | --- |
| Bridge → host | `F1 00`, timestamp (4 bytes), CAN ID (4 bytes), bus/length (1 byte), data (0–8 bytes), `00` |
| Host → bridge | `F1 00`, CAN ID (4 bytes), bus (1 byte), length (1 byte), data (0–8 bytes). The parser discards SavvyCAN's `00` trailer. |

Bit 31 of the wire ID marks a 29-bit extended identifier. In a capture
packet, the high nibble of the bus/length byte holds the bus number and the
low nibble holds the data length. The 32-bit capture timestamp wraps after
about 71.6 minutes.

This capture packet contains standard CAN ID `0x123`, timestamp
`0x04030201`, and data `AA BB` on bus 0.

```text
F1 00 01 02 03 04 23 01 00 00 02 AA BB 00
```

See the [bridge parser](../gvret_mt07_telmod/main/bridge.c),
[GVRET protocol reference](https://github.com/collin80/M2RET/blob/master/CommProtocol.txt),
and [SavvyCAN GVRET client](https://github.com/collin80/SavvyCAN/blob/master/connections/gvretserial.cpp).
For connection instructions, see the [GVRET bridge guide](GVRET-Bridge.md).
