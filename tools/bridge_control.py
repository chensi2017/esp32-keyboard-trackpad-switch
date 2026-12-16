#!/usr/bin/env python3
"""USB setup console. Requires pyserial; some USB adapters reset on open."""
import argparse
import codecs
import sys
import time
import serial
from serial.tools import list_ports

decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")

def read_for(port, seconds, until_done=False):
    deadline = time.monotonic() + seconds
    pending = b""
    while time.monotonic() < deadline:
        chunk = port.read(port.in_waiting or 1)
        if chunk:
            sys.stdout.write(decoder.decode(chunk))
            sys.stdout.flush()
            pending = (pending + chunk)[-4096:]
            if until_done and b"COMMAND DONE" in pending:
                return True
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="Serial port, e.g. /dev/cu.usbmodemXXXX or /dev/ttyUSB0")
    parser.add_argument("command", nargs="*", help="status, ble-scan, connect-ble MAC TYPE, pointer-connect-ble MAC TYPE, trackpad-connect MAC, trackpad-off, slot 0/1, or interactive console")
    args = parser.parse_args()
    if not args.port:
        candidates = [p.device for p in list_ports.comports()
                      if p.vid in (0x1A86, 0x10C4, 0x0403)]
        if len(candidates) != 1:
            parser.error("Pass --port explicitly; no unique ESP32 USB serial adapter found.")
        args.port = candidates[0]
    port = serial.Serial(port=None, baudrate=115200, timeout=0.1)
    port.dtr = False
    port.rts = False
    port.port = args.port
    try:
        port.open()
        read_for(port, 3)

        def send(command):
            port.write((command + "\n").encode("ascii"))
            port.flush()
            if not read_for(port, 45 if command.startswith("connect") else 5, until_done=True):
                raise RuntimeError("板子未确认命令完成，请检查串口和启动日志。")

        if args.command:
            command = " ".join(args.command)
            send(command)
            if command == "ble-scan":
                read_for(port, 16)
            elif command == "scan":
                read_for(port, 15)
                send("stop")
                send("devices")
            else:
                read_for(port, 1)
        else:
            print("BOOT 短按切换 Mac A/B。命令：ble-scan、connect-ble 地址 类型、trackpad-connect 地址、status、slot 0、slot 1；exit 退出。")
            send("status")
            while True:
                command = input("bridge> ").strip()
                if command in ("exit", "quit"):
                    break
                if command:
                    send(command)
                    if command == "ble-scan":
                        read_for(port, 16)
                    elif command == "scan":
                        read_for(port, 15)
                        send("stop")
                        send("devices")
    finally:
        port.close()


if __name__ == "__main__":
    try:
        main()
    except (serial.SerialException, RuntimeError, KeyboardInterrupt, EOFError) as exc:
        print("\n" + str(exc), file=sys.stderr)
        sys.exit(1)
