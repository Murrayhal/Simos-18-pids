#!/usr/bin/env python3
"""Capture and decode CAN logs from the sps_sniffer firmware.

  python sps_log.py capture --port COM5 --out setting2.log   (needs: pip install pyserial)
  python sps_log.py decode setting2.log
  python sps_log.py decode --no-time setting2.log > setting2.txt   (for diffing two runs)

Diagnostic messages (CAN IDs 0x700-0x7FF) are reassembled from ISO-TP frames
and labelled as UDS requests and responses. Other IDs are printed raw.
"""
import argparse
import string

UDS_SERVICES = {
    0x10: "DiagnosticSessionControl", 0x11: "ECUReset", 0x14: "ClearDTCs",
    0x19: "ReadDTCs", 0x22: "ReadDataByIdentifier", 0x23: "ReadMemoryByAddress",
    0x27: "SecurityAccess", 0x28: "CommunicationControl",
    0x2C: "DynamicallyDefineDataIdentifier", 0x2E: "WriteDataByIdentifier",
    0x2F: "IOControlByIdentifier", 0x31: "RoutineControl", 0x34: "RequestDownload",
    0x35: "RequestUpload", 0x36: "TransferData", 0x37: "RequestTransferExit",
    0x3D: "WriteMemoryByAddress", 0x3E: "TesterPresent", 0x85: "ControlDTCSetting",
}
NEGATIVE_CODES = {
    0x10: "generalReject", 0x11: "serviceNotSupported", 0x12: "subFunctionNotSupported",
    0x13: "incorrectLength", 0x22: "conditionsNotCorrect", 0x24: "requestSequenceError",
    0x31: "requestOutOfRange", 0x33: "securityAccessDenied", 0x35: "invalidKey",
    0x36: "exceededNumberOfAttempts", 0x37: "requiredTimeDelayNotExpired",
    0x78: "responsePending", 0x7E: "subFunctionNotSupportedInActiveSession",
    0x7F: "serviceNotSupportedInActiveSession",
}
DATA_IDENTIFIERS = {  # standard ISO 14229 identifiers that VW/Audi ECUs use
    0xF187: "spare part number", 0xF189: "software version", 0xF18C: "ECU serial number",
    0xF190: "VIN", 0xF191: "hardware number", 0xF197: "system name", 0xF1A3: "hardware version",
}
SESSIONS = {0x01: "default", 0x02: "programming", 0x03: "extended"}
CAN_IDS = {
    0x7DF: "to all", 0x7E0: "to engine", 0x7E8: "from engine",
    0x7E1: "to gearbox", 0x7E9: "from gearbox",
}


def capture(port, out, baud):
    import serial  # pip install pyserial

    with serial.Serial(port, baud, timeout=1) as ser, open(out, "w") as f:
        print(f"Logging {port} to {out}. Press Ctrl+C to stop.")
        try:
            while True:
                line = ser.readline().decode("ascii", "replace").strip()
                if line:
                    print(line)
                    f.write(line + "\n")
                    f.flush()
        except KeyboardInterrupt:
            print(f"\nSaved {out}")


def read_frames(path):
    """Yield (ms, can_id, data) for each frame line in a log file.

    Notes added from the phone ("# note <ms> <text>") come through as
    (None, None, text).
    """
    with open(path) as f:
        for line in f:
            if line.startswith("# note"):
                parts = line.split(maxsplit=3)
                yield None, None, parts[3].strip() if len(parts) > 3 else ""
                continue
            parts = line.split()
            if len(parts) < 3 or parts[0].startswith("#"):
                continue
            try:
                ms, can_id, dlc = int(parts[0]), int(parts[1], 16), int(parts[2])
                data = bytes(int(b, 16) for b in parts[3:3 + dlc])
            except ValueError:
                continue  # remote frame or a corrupted line
            yield ms, can_id, data


def messages(frames):
    """Reassemble ISO-TP messages. Yields (ms, can_id, payload, is_diagnostic)."""
    pending = {}  # can_id -> (ms of first frame, total length, bytes so far)
    for ms, can_id, data in frames:
        if can_id is None:  # a note
            yield ms, can_id, data, False
            continue
        if not 0x700 <= can_id <= 0x7FF or not data:
            yield ms, can_id, data, False
            continue
        kind = data[0] >> 4
        if kind == 0:  # single frame
            yield ms, can_id, data[1:1 + (data[0] & 0x0F)], True
        elif kind == 1 and len(data) >= 2:  # first frame of a long message
            length = ((data[0] & 0x0F) << 8) | data[1]
            pending[can_id] = (ms, length, bytearray(data[2:]))
        elif kind == 2 and can_id in pending:  # consecutive frame
            start, length, buf = pending[can_id]
            buf += data[1:]
            if len(buf) >= length:
                del pending[can_id]
                yield start, can_id, bytes(buf[:length]), True
        # kind 3 is flow control, which only paces the transfer


def as_text(data):
    """Show bytes as text too when they are all printable (VINs, part numbers)."""
    text = data.decode("ascii", "replace")
    if data and all(c in string.printable and c not in "\t\n\r\x0b\x0c" for c in text):
        return f' "{text}"'
    return ""


def describe(p):
    """Label a UDS payload."""
    if not p:
        return ""
    if p[0] == 0x7F and len(p) >= 3:
        service = UDS_SERVICES.get(p[1], f"service {p[1]:02X}")
        return f"REFUSED {service}: {NEGATIVE_CODES.get(p[2], f'code {p[2]:02X}')}"
    if p[0] in UDS_SERVICES:
        sid, label = p[0], UDS_SERVICES[p[0]]
    elif p[0] - 0x40 in UDS_SERVICES:
        sid, label = p[0] - 0x40, UDS_SERVICES[p[0] - 0x40] + " OK"
    else:
        return "(not a standard UDS service)"

    rest = p[1:]
    if sid in (0x22, 0x2E) and len(rest) >= 2:
        did = (rest[0] << 8) | rest[1]
        name = DATA_IDENTIFIERS.get(did)
        label += f" {did:04X}" + (f" ({name})" if name else "") + as_text(rest[2:])
    elif sid == 0x10 and rest:
        label += f" {SESSIONS.get(rest[0], f'{rest[0]:02X}')}"
    elif sid == 0x27 and rest:
        label += " request seed" if rest[0] % 2 else " send key"
    elif sid == 0x31 and len(rest) >= 3:
        action = {1: "start", 2: "stop", 3: "results"}.get(rest[0], f"{rest[0]:02X}")
        label += f" {action} routine {(rest[1] << 8) | rest[2]:04X}"
    return label


def decode(path, show_time):
    first_ms = None
    for ms, can_id, payload, diagnostic in messages(read_frames(path)):
        if can_id is None:
            print(f"\n---- {payload}")
            continue
        first_ms = ms if first_ms is None else first_ms
        when = f"{(ms - first_ms) / 1000:9.3f}  " if show_time else ""
        hex_bytes = " ".join(f"{b:02X}" for b in payload)
        where = f"{can_id:03X} {CAN_IDS.get(can_id, ''):12}"
        if diagnostic:
            print(f"{when}{where} {hex_bytes:<30} {describe(payload)}")
        else:
            print(f"{when}{where} {hex_bytes}   (raw frame)")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    cap = sub.add_parser("capture", help="record the board's serial output to a file")
    cap.add_argument("--port", required=True, help="e.g. COM5 or /dev/ttyACM0")
    cap.add_argument("--out", required=True, help="log file to write")
    cap.add_argument("--baud", type=int, default=115200)
    dec = sub.add_parser("decode", help="print a log as labelled diagnostic messages")
    dec.add_argument("log")
    dec.add_argument("--no-time", action="store_true", help="omit timestamps, for diffing runs")
    args = parser.parse_args()

    if args.command == "capture":
        capture(args.port, args.out, args.baud)
    else:
        decode(args.log, not args.no_time)


if __name__ == "__main__":
    main()
