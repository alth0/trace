# GVRET protocol

The bridge implements the SavvyCAN binary subset for one Classic CAN bus. Native USB and Wi-Fi TCP carry the same byte stream. The host enables capture with the standalone byte `E7`. Commands and replies begin with `F1` and an opcode. Multi-byte integers are little-endian. Opcodes and byte literals below are hexadecimal. [Bridge parser](../gvret_mt07_telmod/main/bridge.c)

## Commands

| Opcode | Request payload after opcode | Reply or action |
| --- | --- | --- |
| `00` | ID, bus, length and data | Submit a valid bus 0 frame in active mode. No reply. |
| `01` | None | `F1 01` and 4 bytes of uptime in µs (low 32 bits). |
| `05` | 8 bytes | Consume bus settings. Bitrate and mode remain build-time settings. No reply. |
| `06` | None | 12 bytes total. Bus 0 flag byte is `11` in listen-only mode or `01` in active mode, followed by its 32-bit bitrate. The five bus 1 bytes are zero. |
| `07` | None | 8 bytes total. First reply payload byte is bridge build number 1. The other payload bytes are zero. |
| `09` | None | `F1 09 DE AD`. |
| `0C` | None | `F1 0C 01` for one bus. |
| `0D` | None | `F1 0D` followed by 15 zero bytes for extra bus parameters. |

The parser also consumes GPIO output (`04`), single-wire mode (`08`), system type (`0A`) and echo (`0B`) requests without acting on them. A gap above 250 ms clears an incomplete request. The transport reset clears streaming state.

## Frame layout

| Direction | Bytes in wire order |
| --- | --- |
| Bridge → host | `F1 00`, timestamp (4 bytes), CAN ID (4 bytes), bus/length (1 byte), data (0–8 bytes), `00` trailer. |
| Host → bridge | `F1 00`, CAN ID (4 bytes), bus (1 byte), length (1 byte), data (0–8 bytes). A SavvyCAN `00` trailer is ignored between commands. |

Wire ID bit 31 marks an extended identifier. The standard ID fits in 11 bits and an extended ID in 29 bits. In capture packets, the high nibble of the bus/length byte holds the bus number and the low nibble holds payload length. The 32-bit microsecond capture clock wraps after about 71.6 minutes.

For example, the following capture has timestamp `0x04030201`, standard CAN ID `0x123`, bus 0 and data `AA BB`.

```text
F1 00 01 02 03 04 23 01 00 00 02 AA BB 00
```

[GVRET setup](GVRET-Bridge.md) · [Upstream GVRET protocol reference](https://github.com/collin80/M2RET/blob/master/CommProtocol.txt) · [SavvyCAN serial client source](https://github.com/collin80/SavvyCAN/blob/master/connections/gvretserial.cpp)
