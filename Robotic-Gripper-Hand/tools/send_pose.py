"""Send a 7-byte pose frame to the ESP32 over UART.

Usage: python send_pose.py GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS]
Order matches arm_cmd_t. FLAGS defaults to 0.
"""
import os
import sys
import time

import serial

# Same candidates (and order) as esp-env.sh
PORT_CANDIDATES = ["/dev/ttyUSB0", "/dev/ttyUSB1", "/dev/ttyACM0", "/dev/ttyACM1"]
BAUDRATE = 115200


def find_port():
    for candidate in PORT_CANDIDATES:
        if os.path.exists(candidate):
            return candidate
    return None


def main():
    values = [int(arg) for arg in sys.argv[1:]]
    if len(values) not in (6, 7):
        sys.exit("Usage: python send_pose.py GRIPPER ROTATION WRIST ELBOW SHOULDER BASE [FLAGS]")
    if len(values) == 6:
        values.append(0)  # flags byte

    port = find_port()
    if port is None:
        sys.exit("No board found. Tried: " + ", ".join(PORT_CANDIDATES))

    frame = bytes(values)
    print(f"Using port {port} at {BAUDRATE} baud")

    with serial.Serial(port, BAUDRATE, timeout=1) as ser:
        time.sleep(2)  # the board may reset when the port is opened
        ser.reset_input_buffer()  # drop boot messages
        print(f"Sending frame: {frame.hex(' ')}")
        ser.write(frame)  # all 7 bytes in one write
        ser.flush()

        time.sleep(1)
        reply = ser.read(ser.in_waiting)
        if reply:
            print("Board output:")
            print(reply.decode(errors="replace"))
        else:
            print("No output from the board")


if __name__ == "__main__":
    main()
