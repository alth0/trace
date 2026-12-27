"""Read TurnScope GVRET controller diagnostics over Wi-Fi TCP."""

import argparse
import socket
import struct
import time


START = 0xF1
DIAGNOSTICS = 0x7E
STATUS = struct.Struct("<6B8I")
PROBE_SIZES = {0x0C: 3, 0x06: 12, 0x07: 8}
MODES = ("Listen-only", "Normal", "Acknowledged receive")
STATES = ("Error active", "Error warning", "Error passive", "Bus off")
ERRORS = ("arbitration", "bit", "form", "stuff", "ACK")


def packets(connection):
    """Read complete packets; payload bytes may contain a GVRET prefix."""
    buffer = bytearray()
    while True:
        while len(buffer) >= 2:
            if buffer[0] != START:
                raise ValueError("Unexpected byte from the GVRET bridge")
            opcode = buffer[1]
            if opcode == 0:
                if len(buffer) < 11:
                    break
                size = 12 + (buffer[10] & 0x0F)
                if size > 20:
                    raise ValueError("Invalid Classic CAN payload length")
            elif opcode == DIAGNOSTICS:
                size = STATUS.size
            elif opcode in PROBE_SIZES:
                size = PROBE_SIZES[opcode]
            else:
                raise ValueError(f"Unexpected GVRET opcode 0x{opcode:02X}")
            if len(buffer) < size:
                break
            packet = bytes(buffer[:size])
            del buffer[:size]
            yield opcode, packet
        try:
            data = connection.recv(4096)
        except socket.timeout:
            yield None, b""
            continue
        if not data:
            raise ConnectionError("The bridge closed the connection")
        buffer.extend(data)


def probe(connection, stream):
    """Query the standard GVRET handshake without starting capture."""
    connection.sendall(bytes((START, 0x0C, START, 0x06, START, 0x07)))
    replies = {}
    deadline = time.monotonic() + 3
    while len(replies) < len(PROBE_SIZES):
        opcode, packet = next(stream)
        if time.monotonic() >= deadline:
            missing = PROBE_SIZES.keys() - replies.keys()
            raise TimeoutError("Missing GVRET reply: " + ", ".join(f"0x{x:02X}" for x in sorted(missing)))
        if opcode in PROBE_SIZES:
            replies[opcode] = packet
    for opcode in PROBE_SIZES:
        print(f"GVRET 0x{opcode:02X}: {replies[opcode].hex(' ').upper()}")
    bus_count = replies[0x0C][2]
    flags = replies[0x06][2]
    bitrate = struct.unpack_from("<I", replies[0x06], 3)[0]
    build = struct.unpack_from("<H", replies[0x07], 2)[0]
    print(f"Reported buses: {bus_count}")
    print(f"Bus 0: {'enabled' if flags & 1 else 'disabled'}, "
          f"{'listen-only' if flags & 0x10 else 'active'}, {bitrate} bit/s")
    print(f"Firmware build: {build}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.4.1", help="Bridge IP address")
    parser.add_argument("--port", type=int, default=23, help="Bridge TCP port")
    parser.add_argument("--duration", type=int, default=20, help="Number of seconds to monitor")
    parser.add_argument("--probe", action="store_true", help="Read standard GVRET bus settings and exit")
    args = parser.parse_args()

    try:
        with socket.create_connection((args.host, args.port), timeout=3) as connection:
            connection.settimeout(0.1)
            stream = packets(connection)
            if args.probe:
                probe(connection, stream)
                return
            # Enable capture and request diagnostic snapshots. Neither command sends a CAN frame.
            connection.sendall(bytes((0xE7, START, DIAGNOSTICS)))
            previous = None
            wire_frames = 0
            first = True
            start = time.monotonic()
            deadline = start + max(args.duration, 1)
            query_sent = start
            pending = True
            next_query = start + 1
            while True:
                opcode, packet = next(stream)
                now = time.monotonic()
                if pending and now - query_sent >= 3:
                    raise TimeoutError("No diagnostic status received")
                if now >= deadline and not pending:
                    return
                if not pending and now >= next_query:
                    connection.sendall(bytes((START, DIAGNOSTICS)))
                    query_sent = now
                    next_query = now + 1
                    pending = True
                if opcode is None:
                    continue
                if opcode == 0:
                    wire_frames += 1
                    if first:
                        timestamp, identifier = struct.unpack_from("<II", packet, 2)
                        print(f"First CAN frame: ID 0x{identifier:08X}, uptime {timestamp} us")
                        first = False
                    continue
                (_, _, version, mode, state, _, bitrate, rx, dropped, encoded,
                 bus_err, flags, rec, tec) = STATUS.unpack(packet)
                if version != 1 or mode >= len(MODES) or state >= len(STATES):
                    raise ValueError("Unrecognized diagnostics format")
                if previous is None:
                    print(f"{MODES[mode]}, {bitrate} bit/s")
                    print(f"Since boot: RX {rx}, encoded {encoded}, dropped {dropped}, "
                          f"bus errors {bus_err}, REC {rec}, TEC {tec}")
                    print(" RX/s    Wire/s  Encoded/s  QueueDrops/s  Errors/s   REC  TEC  State / last error")
                else:
                    counts = (rx, encoded, dropped, bus_err)
                    rx_delta, encoded_delta, drops_delta, errors_delta = (
                        (now - old) & 0xFFFFFFFF for now, old in zip(counts, previous))
                    errors = ", ".join(name for bit, name in enumerate(ERRORS) if flags & (1 << bit))
                    print(f"{rx_delta:6d} {wire_frames:9d} {encoded_delta:10d} {drops_delta:13d}"
                          f" {errors_delta:10d} {rec:5d} {tec:4d}  {STATES[state]} / {errors or 'none'}",
                          flush=True)
                previous = (rx, encoded, dropped, bus_err)
                wire_frames = 0
                pending = False
    except (OSError, ValueError, StopIteration) as error:
        parser.exit(1, f"Diagnostics failed: {error}\n"
                    "Close SavvyCAN and use the updated TurnScope GVRET Wi-Fi firmware.\n")


if __name__ == "__main__":
    main()
