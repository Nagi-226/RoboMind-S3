"""Capture actual board logs without printing stored Wi-Fi credentials."""
import argparse
from pathlib import Path
import time
import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", default="COM3")
parser.add_argument("--seconds", type=int, default=45)
parser.add_argument("--reset", action="store_true")
parser.add_argument("--output", required=True)
args = parser.parse_args()
port = serial.Serial(port=None, baudrate=115200, timeout=.2)
port.port = args.port
port.dtr = False
port.rts = False
port.open()
if args.reset:
    # USB Serial/JTAG needs the ROM reset handshake to restart a running app.
    # Keep the same serial handle so the first application boot lines are captured.
    from esptool.targets.esp32s3 import ESP32S3ROM
    device = ESP32S3ROM(port)
    device.connect(mode="usb_reset")
    port.reset_input_buffer()
    device.hard_reset()
    port.timeout = .2
deadline = time.monotonic() + args.seconds
output = Path(args.output)
output.parent.mkdir(parents=True, exist_ok=True)
with output.open("wb") as stream:
    while time.monotonic() < deadline:
        data = port.read(port.in_waiting or 1)
        if data:
            stream.write(data)
port.close()
print(f"Captured serial log: {output} ({output.stat().st_size} bytes)")
