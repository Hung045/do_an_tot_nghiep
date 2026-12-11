"""Send a battery calibration command without using ESP-IDF Monitor input."""
import argparse
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["status", "full", "test_full", "test_empty", "cancel", "resume"])
    parser.add_argument("--port", required=True)
    args = parser.parse_args()
    import serial
    with serial.Serial(port=None, baudrate=115200, timeout=0.25) as link:
        link.dtr = False
        link.rts = False
        link.port = args.port
        link.open()
        time.sleep(0.3)
        link.reset_input_buffer()
        link.write(("\nbattery " + args.command + "\n").encode("ascii"))
        deadline = time.monotonic() + 8
        responded = False
        rejected = False
        while time.monotonic() < deadline:
            line = link.readline().decode("utf-8", errors="replace").strip()
            if "BATTERY command=" in line or "BATTERY scope=" in line or "BATTERY save failed" in line:
                print(line)
                responded |= "BATTERY scope=" in line
                rejected |= "REJECTED" in line or "save failed" in line
        if rejected:
            raise SystemExit("Command rejected or save failed; check the response above.")
        if not responded:
            raise SystemExit("No battery response. Close Monitor, check port and firmware; command was not retried.")


if __name__ == "__main__":
    main()
