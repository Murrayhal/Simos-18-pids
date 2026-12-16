# Recording the Revo SPS with a LilyGO T-2CAN

This setup records the CAN traffic on the OBD port while the Revo SPS changes mode, then decodes it into labelled diagnostic messages. The board runs in listen-only mode: it never transmits or acknowledges anything, so it can't change anything on the car.

## What you need

- A LilyGO T-2CAN. This needs the standard version: the T-2CAN-FD uses different chips and won't run this sketch.
- An OBD-II Y-splitter (one male plug, two female sockets) with all 16 pins wired.
- An OBD-II male breakout or pigtail, to wire the splitter to the board's screw terminals.
- A laptop with a USB-C cable, the Arduino IDE, and Python 3 with `pip install pyserial`.
- A multimeter, for the termination check.

## Wiring

| OBD pin | Signal | T-2CAN terminal |
|---|---|---|
| 6 | CAN-H | CAN2 H |
| 14 | CAN-L | CAN2 L |
| 5 | Signal ground | CAN2 GND |

- Power the board from the laptop's USB and leave OBD pin 16 (+12 V) off the board. The SPS gets its power from its own socket on the splitter.
- CAN2 is the channel on the ESP32-S3's built-in CAN controller, the one the sketch uses. Check the terminal labels against LilyGO's pin map for your board revision.

### Termination

A CAN bus needs 120 Ω at each end. Check before connecting:

1. With the ignition off and the car asleep (about 10 minutes after locking it), measure the resistance between OBD pins 6 and 14.
   - About 60 Ω: the bus is already terminated at both ends, so turn the T-2CAN's termination off.
   - About 120 Ω: leave the T-2CAN's termination on.
   - If the reading wanders, the car isn't asleep yet. Don't disconnect the battery to get a cleaner reading, because that can reset the Revo settings.
2. To see whether the board's termination is on, unpower and disconnect the board, then measure across its CAN2 H and L terminals. About 120 Ω means it's on. Some boards switch it with a DIP switch; on others it's a resistor you remove.

## Flashing the board

1. In the Arduino IDE, open Boards Manager and install **esp32** by Espressif.
2. Open `sps_sniffer/sps_sniffer.ino` and select the board **ESP32S3 Dev Module**, then upload.
3. Open Serial Monitor at 115200 baud. You should see `# sps_sniffer ready: 500 kbit/s, listen-only`.
   - If nothing appears, set **Tools → USB CDC On Boot → Enabled** and upload again.
4. Close Serial Monitor before capturing. Only one program can use the port at a time.

## Bench test (optional, no car needed)

The SPS takes its power from OBD pin 16, so you can see the first message it sends on the desk. This also proves the logger works before you take it to the car.

You need a female OBD socket breakout for the SPS to plug into, and a 12 V supply of at least 0.5 A.

| SPS socket pin | Connect to |
|---|---|
| 16 | +12 V |
| 4 and 5 | 0 V, and CAN2 GND on the T-2CAN |
| 6 | CAN2 H |
| 14 | CAN2 L |

1. Turn the T-2CAN's termination on. It's the only resistor on this short bus.
2. In the sketch, set `BENCH_MODE = true` and upload. A CAN sender keeps resending a frame until something acknowledges it, so on the bench the T-2CAN has to do that job. It still sends nothing of its own.
3. Start a capture to `bench.log`, set the dial to a setting, and power up the SPS.
4. Expect its opening request, then retries or an error beep, because no ECU answers.
5. Set `BENCH_MODE = false` and upload again before using the board in the car.

## Recording

Keep the engine off throughout.

1. Plug the splitter into the car and connect the T-2CAN to one socket. Leave the other socket empty for now.
2. Record a baseline:
   ```
   python sps_log.py capture --port COM5 --out baseline.log
   ```
   - The port is `COMx` on Windows (see Device Manager), `/dev/cu.usbmodem…` on a Mac, or `/dev/ttyACM0` on Linux.
   - Turn the ignition on, wait 30 s, turn it off, then press Ctrl+C.
   - On MQB cars the OBD bus is normally silent when no tester is connected. Anything in this log is background traffic to ignore later.
3. For each run, start a new capture file, for example `setting2_run1.log`. Then do the normal SPS procedure with the SPS in the splitter's other socket:
   - turn the ignition on and wait 10 s
   - set the dial and plug in the SPS
   - wait for the beep, then unplug it
   - turn the ignition off and wait 10 s
   - stop the capture
4. Record setting 2 twice, then setting 3 twice, then finish on the setting you drive on.
   - Two runs per setting show which bytes change every time (such as a security seed) and which change with the setting.
   - If you also record anti-theft, switch back to a driving setting before you drive.

### If nothing shows up

- **`# bus_errors=` keeps climbing during a run:** the wiring, termination or bit rate is wrong.
- **No lines appear at all during an SPS run:** check the wiring first. If it's correct, swap `CAN_TX_PIN` and `CAN_RX_PIN` in the sketch and upload again.

## Decoding

```
python sps_log.py decode setting2_run1.log
```

To compare two runs, strip the timestamps and diff the results:

```
python sps_log.py decode --no-time setting2_run1.log > s2.txt
python sps_log.py decode --no-time setting3_run1.log > s3.txt
diff s2.txt s3.txt        (Windows: fc s2.txt s3.txt)
```

## What to look for

| In the decoded log | What it means |
|---|---|
| `7E0 to engine`, `7E8 from engine` | Requests to the engine ECU and its replies |
| `ReadDataByIdentifier F187 / F189 / F190` | The SPS reading the part number, software version or VIN, probably to check it's talking to a Revo-flashed ECU |
| `SecurityAccess request seed` / `send key` | An unlock. If the seed differs between runs, a recording can't simply be replayed, because the key is calculated from the seed |
| The message that differs between setting 2 and setting 3 runs | The mode command. Likely a `WriteDataByIdentifier` (2E), `RoutineControl` (31) or `WriteMemoryByAddress` (3D), but Revo may use something non-standard |
| `ECUReset` near the end | The SPS restarting the ECU itself to load the new mode |
| `REFUSED ...` | A request the ECU rejected. `responsePending` just means "wait" |

Sending messages to the car is a separate step. Work out what the SPS does before trying it, because a wrong write to a tuned ECU may need your dealer to fix.

## About the SPS hardware

From photos of an opened SPS (PCB marked "(c) Revo Developments Ltd. 2008"):

- **Microchip PIC18F4550:** the processor. It has USB built in, which serves the USB-B port used by Revo's PC software and for firmware updates.
- **Microchip MCP2515:** a standalone CAN controller connected to the PIC. It's the same chip as CAN1 on the T-2CAN, so the SPS sends ordinary CAN frames that this logger can record.
- **24 MHz crystal:** the PIC's clock, which it multiplies up to run USB.
- **Two 8-pin chips beside the OBD pins (markings unreadable):** almost certainly line transceivers. One would be for CAN, and probably one for K-line, the single-wire serial bus on older cars that gave the "serial port switch" its name.
- **U3:** a voltage regulator that powers the board from the car's 12 V.
- **Square metal part next to U3:** probably the buzzer.

The label on that unit reads, as far as the photo allows: 0 Communications, 1 Stock, 2 Performance A, 3 Performance B, 4 Performance C, 5 Anti-theft ON, 6 Anti-theft OFF, 9 Firmware update. Labels vary with the software the dealer set up.
