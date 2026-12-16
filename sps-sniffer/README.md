# Recording the Revo SPS with a LilyGO T-2CAN

This setup records the CAN traffic on the OBD port while the Revo SPS changes mode, and decodes it into labelled diagnostic messages. In the car the board runs listen-only: it never transmits or acknowledges anything, so it can't change anything on the car.

You can read it two ways:

- **On your phone:** the board makes its own Wi-Fi network and serves a page with a live, decoded view, notes and a log download. No app needed.
- **On a laptop:** over USB, with `sps_log.py`.

## What you need

- A LilyGO T-2CAN. It must be the standard version: the T-2CAN-FD uses different chips and won't run this sketch.
- An OBD-II Y-splitter (one male plug, two female sockets) with all 16 pins wired.
- An OBD-II male breakout or pigtail, to wire the splitter to the board's screw terminals.
- A computer with the Arduino IDE, once, to flash the board.
- For phone use: a USB power bank and a USB-C cable to power the board.
- For laptop use: Python 3 with `pip install pyserial`.
- A multimeter, for the termination check.

## Wiring

| OBD pin | Signal | T-2CAN terminal |
|---|---|---|
| 6 | CAN-H | CAN2 H |
| 14 | CAN-L | CAN2 L |
| 5 | Signal ground | CAN2 GND |

- **Power:** power the board over USB, from the power bank or the laptop. Leave OBD pin 16 (+12 V) off the board; the SPS gets its power from its own socket on the splitter.
  - The board also accepts 12–24 V on its DC input. With the engine off a car sits at about 12.0–12.6 V, at the bottom of that range, which is why USB is the safer choice.
- **Channel:** CAN2 is the channel on the ESP32-S3's built-in CAN controller, the one the sketch uses. Check the terminal labels against LilyGO's pin map for your board revision.

### Termination

A CAN bus needs 120 Ω at each end. Check before connecting:

1. With the ignition off and the car asleep (about 10 minutes after locking it), measure the resistance between OBD pins 6 and 14.
   - About 60 Ω: the bus is already terminated at both ends, so turn the T-2CAN's termination off.
   - About 120 Ω: leave the T-2CAN's termination on.
   - If the reading wanders, the car isn't asleep yet. Don't disconnect the battery to get a cleaner reading, because that can reset the Revo settings.
2. To see whether the board's termination is on, unpower and disconnect the board, then measure across its CAN2 H and L terminals. About 120 Ω means it's on. Some boards switch it with a DIP switch; on others it's a resistor you remove.

## Flashing the board

1. In the Arduino IDE, open Boards Manager and install **esp32** by Espressif.
2. Open `sps_sniffer/sps_sniffer.ino`. At the top, change `WIFI_PASSWORD` to your own (at least 8 characters).
3. Select the board **ESP32S3 Dev Module** and upload.
4. To check it's working, open Serial Monitor at 115200 baud and look for `# sps_sniffer ready: 500 kbit/s, listen-only`.
   - If nothing appears, set **Tools → USB CDC On Boot → Enabled** and upload again.
   - Close Serial Monitor afterwards, before capturing with `sps_log.py`. Only one program can use the port at a time.

## Reading it on your phone

1. Power the board. On your phone, join the Wi-Fi network **sps-sniffer** with your password.
   - The network has no internet. If your phone asks, choose to stay connected.
2. Open **http://192.168.4.1** in Safari or Chrome.
   - If the page doesn't load, turn mobile data off while you use it. Some phones send traffic over mobile data when the Wi-Fi has no internet.
3. The page fills in as frames arrive and decodes them as they come in. Requests are blue, replies green, refusals red.
4. **Add note** puts a marker in the log, such as "setting 2 run 1". Use one before each SPS run so the runs are easy to tell apart.
5. **Download** saves the log as a file (on an iPhone it goes to Files → Downloads). It decodes with `sps_log.py` on a computer, notes included.
6. **New run** clears the log. Download first if you want to keep it.

The board holds about 2,800 lines, which is plenty for many SPS runs. When it's full, the page says so: download the log, then start a new run.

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
3. Open the phone page (or start a laptop capture), set the dial to a setting, and power up the SPS.
4. Expect its opening request, then retries or an error beep, because no ECU answers.
5. Set `BENCH_MODE = false` and upload again before using the board in the car.

## Recording in the car

Keep the engine off throughout.

1. Plug the splitter into the car and connect the T-2CAN to one socket. Leave the other socket empty for now.
2. Record a baseline: turn the ignition on, wait 30 s, then turn it off.
   - On MQB cars the OBD bus is normally silent when no tester is connected. Anything that shows up here is background traffic to ignore later.
3. For each run, add a note on the phone (or start a new laptop capture file). Then do the normal SPS procedure with the SPS in the splitter's other socket:
   - turn the ignition on and wait 10 s
   - set the dial and plug in the SPS
   - wait for the beep, then unplug it
   - turn the ignition off and wait 10 s
4. Record setting 2 twice, then setting 3 twice, then finish on the setting you drive on.
   - Two runs per setting show which bytes change every time (such as a security seed) and which change with the setting.
   - If you also record anti-theft, switch back to a driving setting before you drive.
5. Download the log from the phone.

On a laptop instead, record each run to its own file and stop each capture with Ctrl+C:

```
python sps_log.py capture --port COM5 --out setting2_run1.log
```

The port is `COMx` on Windows (see Device Manager), `/dev/cu.usbmodem…` on a Mac, or `/dev/ttyACM0` on Linux.

### If nothing shows up

- **`# bus_errors=` keeps climbing during a run:** the wiring, termination or bit rate is wrong.
- **No lines appear at all during an SPS run:** check the wiring first. If it's correct, swap `CAN_TX_PIN` and `CAN_RX_PIN` in the sketch and upload again.

## Decoding on a computer

```
python sps_log.py decode sps-run1.log
```

Notes appear as `---- setting 2 run 1` lines. To compare two runs, decode each without timestamps and diff the results:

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
