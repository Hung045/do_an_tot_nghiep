# ESP32 vehicle safety demo

The integrated firmware always requires the MPU6050 for motor operation. If
the MPU6050 is missing or fails, PWM and relay are locked off; there is no
compile-time motor-only bypass. Return throttle to <=2% to arm, increase to
>=5% to start, and return to <=2% to stop. There is no overcurrent shutdown.

This is the firmware workspace for the ESP32 DOIT DevKit V1 graduation-project
mock-up. It is an early prototype, not a complete or certified vehicle safety
system.

## Project structure

```text
software/
├── CMakeLists.txt
├── sdkconfig.defaults
├── main/
│   ├── CMakeLists.txt           Dependencies for the app component
│   └── main.cpp                 Integrated vehicle tasks and control logic
└── components/
    ├── board_config/            Shared default GPIO and peripheral settings
    ├── crash_detector/          MPU6050 tilt measurement and crash threshold
    ├── motor_controller/        Throttle ADC, motor PWM, and relay
    ├── headlight_controller/    Headlight brightness and adaptive MG90S steering
    ├── power_monitor/           INA219 register driver and configurable shunt calibration
    ├── gps_tracker/             NEO-6M UART/NMEA RMC+GGA reader
    ├── data_logger/             AT24C512N CRC-protected circular telemetry log
    ├── telemetry_link/          Wi-Fi and MQTT telemetry/event publishing
    └── project_types/            Shared telemetry and event data types
```

Each hardware/feature component owns its `CMakeLists.txt`, public headers in
`include/`, and implementation source. `board_config` also initializes the two
hardware I2C buses; `project_types` is header-only. Test modules directly from `main/main.cpp`;
there are no separate example projects or motor-only test modes.

## Current main: integrated vehicle test

The application uses the following FreeRTOS tasks. ESP-IDF also runs its own
Wi-Fi/MQTT tasks.

| Task | Work | Timing / priority |
| --- | --- | --- |
| `vehicle_control` | MPU6050, throttle, safety lock, motor PWM/relay and MG90S | target 20 ms / 5 |
| `vehicle_light` | BH1750 and headlight, including fault blinking | 100 ms delay between updates / 4 |
| `vehicle_telemetry` | GPS, telemetry assembly and Monitor logs | receives snapshots every 200 ms or on state change; waits up to 100 ms between GPS polls when idle; Monitor about 1 s / 3 |
| `vehicle_storage` | INA219/SOC and EEPROM journal | INA219/SOC about 1 s; periodic EEPROM sample about 5 s; events queued separately / 2 |
| `vehicle_network` | Wi-Fi startup and MQTT publishing | waits for queued snapshots / 2 |
| `journal_console` | Serial battery and EEPROM commands | handles commands as they arrive / 1 |

Network writes run only in `vehicle_network`. A one-element queue replaces
pending periodic telemetry with the latest sample. Frames older than 1.5 s are
skipped before publishing; an already-started socket write cannot be recalled.
Individual MQTT network operations use a 2 s timeout, which is not a guarantee
of total end-to-end delivery latency. Slow sends log `MQTT send=... ms`.
GPS/EEPROM/logs and headlight work therefore do not wait on MQTT socket writes.
MPU6050 uses I2C0 with its own mutex. BH1750, EEPROM and INA219 share I2C1
and a separate mutex. EEPROM releases the bus during its internal write cycle.
Task periods remain targets, not hard real-time guarantees.

The crash flag stays latched until reset. Telemetry puts the first crash in a
separate queue and the network task retries until MQTT accepts it into the
bounded QoS 1 outbox. Periodic sample replacement cannot overwrite this event.
This queue/outbox is in RAM: reset or extended offline expiry can still lose an
undelivered event. EEPROM history is separate from MQTT event delivery.

After flashing, verify with motor load power disconnected:

1. Compare throttle in Monitor, `vehicle/motor` and the web with a healthy
   network. Live samples run at 5 Hz; record any persistent delay.
2. Stop the broker for 15 seconds. Monitor and EEPROM should continue updating;
   cover/uncover BH1750 to check that the headlight still responds.
3. Trigger a tilt fault while offline. PWM/relay commands must go to OFF/zero
   and the light must blink. Do not reset yet.
4. Restart the broker. Check that current telemetry resumes without replaying
   a backlog of periodic samples and a `vehicle/event` crash message arrives
   (subscribe before the broker reconnects the ESP32). QoS 1 can duplicate it.
5. Reset only after checking the event. Return throttle to zero to re-arm.

Build checks cannot replace these hardware/network tests.

PWM frequency is temporarily 1 kHz (previously 20 kHz) to diagnose the
LR7843 output appearing near supply voltage at low duty. Compare settled
10%, 20%, and 30% duty readings and motor response; a DC meter does not
verify waveform quality. This shared frequency also applies to the headlight
driver when it is initialized. The current main integrates motor control,
MPU6050 crash detection, GPS, AT24C512N logging, INA219 power measurement,
headlight output, Wi-Fi, MQTT, and the local web dashboard.

`main/main.cpp` starts with relay OFF and PWM zero. Return throttle to 0-2%
to arm on the next valid control sample, then raise it to at least 5% to start.
The relay closes first; PWM starts after a 100 ms settling interval.
PWM uses 0.1% command steps with the existing 10-bit LEDC timer. Raw ADC is
mapped before rounding and smoothed with an EMA (alpha 0.2 per 20 ms).
Duty rises by at most 1 percentage point per iteration and falls by at most
2 points. A full-scale rise takes about 2 s plus relay/filter latency.
Starting also requires filtered throttle >=5%. Stop and fault paths bypass
the ramp. A valid unfiltered throttle sample <=2% stops immediately and clears
the filter and PWM, including brief low-input dips. Logs show throttle and PWM.
The 50-kohm potentiometer still uses the configured ADC endpoints; resistance
is not a multiplier for duty. Wire its ends to 3V3/GND and wiper to GPIO33.
This is open-loop duty control, not proportional measured motor speed.
The startup lock, 5% start threshold and relay settling delay still apply.
Returning to 0-2% sets PWM zero before opening the relay and returns directly
to READY. Startup/reset also requires only one valid low-throttle sample.
ADC or output-command errors latch a stop until reset, retrying both stop
commands. The control loop runs every 20 ms. GPIO26 is driven HIGH to command
the relay ON through the C1815 stage; LOW commands it OFF.
There is no 200 ms stop debounce; response is subject to sampling/scheduling
latency. ADC faults latch a safety stop. Successful stop commands log immediately.
Every 1 second, it logs throttle percent,
alongside the relay and PWM commands and
LOCKED/READY/RELAY_WAIT/RUNNING/FAULT_LOCKED state.
Command values are not physical feedback from the relay contacts or PWM pin.
Live motor, MPU and lighting snapshots are queued every 200 ms (5 Hz), plus
control-state changes. A separate low-priority storage task reads INA219 once
per second and writes periodic EEPROM records once every 5 seconds, plus queued
events; its I2C waits do not block live telemetry.
Power readings older than 2.5 seconds are invalidated. EEPROM write status is
the latest completed write result, not an acknowledgement of each live frame.
Storage and network queues each retain only the newest pending sample.
MQTT connection failures still interrupt web updates; 200 ms is the production
interval, not a guaranteed end-to-end delivery time.
Missing modules are reported through logs and telemetry. A missing MPU6050
always locks motor PWM and relay off while networking and telemetry continue.

Initially verify all commands with motor power disconnected. Full throttle
now commands 100% duty; there is no motor current limit. Fit an appropriately rated flyback diode and
fuse before powered testing; this firmware does not provide overcurrent
protection or detect a disconnected/floating throttle input reliably.
Identify the module terminals by their printed labels, not physical position.
Supply the relay module at its rated 5 V, connect control GND to ESP32 GND,
and drive relay IN through the C1815 stage controlled by GPIO26, with its base
resistor and pull-down. GPIO high commands relay ON with this stage. Use a separate regulated relay supply
if needed; do not connect its positive output to ESP32 3V3.
Use a continuity meter on isolated COM-NO contacts: open when off, closed
when on. Serial logs and a clicking sound alone do not verify the contacts.
Flash and open Monitor. Verify high throttle at reset stays LOCKED/OFF/0%,
one valid low-throttle sample produces READY, and returning to low throttle
stops output. EN/RESET restarts the startup lock. Software cannot guarantee
relay state before GPIO initialization; verify the hardware default state.

MPU6050 has a dedicated board I2C bus guard; BH1750, INA219 and EEPROM share
the auxiliary bus guard. Test each module alone, then verify that a missing module is
reported without publishing a plausible-looking fake measurement.

`PowerMonitor`, `GpsTracker`, and `DataLogger` contain initial drivers.
When called by the application, `TelemetryLink` can connect to Wi-Fi and publish telemetry/event JSON messages
over MQTT. Configure its Wi-Fi SSID, password, and broker URI with
**ESP-IDF: SDK Configuration editor (menuconfig)** under **Vehicle telemetry**.
The local `sdkconfig` may contain the Wi-Fi password and must not be committed.
TelemetryLink initializes NVS before Wi-Fi and reports failures without
automatically erasing stored data. MQTT starts after Wi-Fi obtains an IP if
`CONFIG_DEMO_MQTT_BROKER_URI` is set. For the local Mosquitto setup, use
`mqtt://<broker-LAN-IP>:1883` in firmware and rebuild and flash after changing
the address. The browser subscribes via `ws://<dashboard-host>:9001`.
The local dashboard and WebSocket listener use the same host. See
[dashboard setup](web/README.md) for the HTTP server and broker listeners.

The control task creates a live snapshot about every 200 ms (5 Hz) and
immediately on a state change. The network task uses queued snapshots to
publish motor state on `vehicle/motor` and sensor data on `vehicle/telemetry`.
The Monitor prints about once per second, and the INA219/SOC data can be
reused across several live snapshots. The motor payload includes `uptime_ms`,
`phase`, `raw`, `throttle_pct`, `filtered_pct`, `pwm_pct`, `relay_cmd`
(the commanded relay state) and `fault_reason`.
Offline samples are skipped. The live motor and system streams use direct
QoS 0 publishing so stale periodic samples do not fill the outbox. QoS 1
events use a bounded 8192-byte outbox and may arrive after reconnect. Use
`uptime_ms` to identify sample age. QoS 0 does not guarantee delivery.

On the broker laptop, subscribe before turning the potentiometer:

```powershell
& "<Mosquitto-install-folder>\mosquitto_sub.exe" -h localhost -p 1883 -t "vehicle/#" -v
```

Compare received values with Monitor, then disconnect/reconnect Wi-Fi and
verify the motor loop continues and telemetry resumes. Build and flash the
updated firmware before testing; connection alone does not verify publishing.
Connection and reconnection run through events; the motor loop does not wait
for an access point or IP. An empty SSID skips network startup with an error
log and leaves the motor test running offline.
Motor state and system telemetry use QoS 0. Crash events use
`vehicle/event` with QoS 1. All three publications use `retain=false`.
The dashboard subscribes to `vehicle/#` for monitoring.
Shared pin defaults and device settings are in
`components/board_config/include/BoardConfig.h`.

## Component hand-off

Lamp roll stabilization uses absolute compensation: `target = 90 - roll`,
clamped to 20..160 degrees. This gives nominal 1:1 compensation up to +/-70
 degrees with direct drive, not full stabilization beyond the travel limit.
The fixed mounting reference is `DEMO_SERVO_ROLL_ZERO_DEG`; startup does not
learn a new zero. Center entry is at absolute filtered roll <=0.5 degrees,
exit at >=1 degree; target hysteresis remains 0.25 degrees. Servo smoothing
is 40 ms with a maximum command rate of 50 degrees/second.

MPU reads accel and gyro together (14-byte burst), explicitly configures +/-2g
and +/-250 deg/s, and fuses accelerometer roll with gyro X (or -gyro Y for
alternate mounting). Complementary correction has a 500 ms time constant;
acceleration magnitude outside 0.8..1.2g disables accel correction for that
sample. First read, failed-read recovery and gaps over 100 ms reseed from
accelerometer roll. `DEMO_MPU_ROLL_GYRO_BIAS_DPS` is a manual signed bias
(default zero); there is no automatic stationary calibration. Crash tilt and
its 60-degree/200-ms threshold remain accelerometer-based.

This is a single-axis prototype: gyro bias, sustained cornering acceleration,
combined pitch/yaw motion, servo speed and shaft backlash limit accuracy.
It does not guarantee a level beam during arbitrary vehicle motion. A servo
that spins multiple turns under a fixed pulse must be diagnosed separately.

Monitor prints servo status, roll and commanded angle (one decimal place).
Invalid roll is shown as `nan`; validity, target and nominal pulse width use DEBUG.
These are software values, not measured shaft angle or pin waveform.

With motor load power disconnected, hold roll near zero for 3 seconds, then
at +20 degrees for 3 seconds, then zero, -20 degrees, and zero again.
Expected settled commands are approximately 90, 70, 90, 110, 90 degrees
(off-center targets have up to 0.25-degree hysteresis). Mark the horn's starting
position and check physical return. Multiple full shaft rotations are not an
expected result; diagnose the servo, supply and PWM signal separately if seen.

For the connection test, enter a 2.4 GHz network's SSID and password in
menuconfig > Vehicle telemetry, save, build, flash, and monitor with motor
power disconnected. Success logs `Wi-Fi connected, IP=...` and
`STEP 1 PASS: IP obtained; MQTT remains disabled`. Motor logs continue once
per second. Turn the access point off/on to check disconnect/reconnect;
disconnect logs include a reason code. To test MQTT, set MQTT broker URI to
`mqtt://<broker-LAN-IP>:1883` for a plain local broker, then rebuild and flash.
Expect `Connected to MQTT broker` instead of the Wi-Fi-only STEP 1 message.
The broker must be reachable from the ESP32 network and allow this client.
Do not publish sdkconfig or passwords.

| Component | Start in | Main implementation work |
| --- | --- | --- |
| `crash_detector` | `CrashDetector.cpp` | Calibrate MPU6050 axes, filter tilt, validate fall threshold |
| `motor_controller` | `MotorController.cpp` | Calibrate ADC range, verify PWM/relay polarity and limits |
| `headlight_controller` | `HeadlightController.cpp` | Tune soft-start and adaptive brightness curve |
| `power_monitor` | `PowerMonitor.cpp` | Confirm module address/shunt calibration; calibrate battery state-of-charge model |
| `gps_tracker` | `GpsTracker.cpp` | Test UART2 wiring and NMEA fixes outdoors; validate stale-fix handling |
| `data_logger` | `FlightRecorder.cpp`, `DataLogger.cpp` | JNL3 sample/event rings, CSV export, verified page writes and legacy reads |
| `telemetry_link` | `TelemetryLink.cpp` | Configure a private broker if needed; verify topic/payload and reconnect behavior |

Keep motor cut-off local and independent of Wi-Fi. Initialize buses through
`BoardI2c::initialize(port)` and protect each transaction with that port's
`BoardI2c::LockGuard`. Keep EEPROM access in the storage task; the bus mutex
does not serialize whole multi-page EEPROM operations across multiple callers.

## Default pin map

Defaults target the classic ESP32 DOIT DevKit V1. Confirm every pin against the
actual board and modules before wiring.

| Function | ESP32 pin |
| --- | --- |
| Throttle potentiometer wiper | GPIO33 / ADC1_CHANNEL_5 (oneshot `ADC_CHANNEL_5`) |
| LR7843 motor driver PWM input | GPIO32 |
| Headlight PWM (P1) | GPIO25 |
| C1815 relay control stage | GPIO26 (high commands relay ON) |
| MG90S positional servo signal | GPIO27 (LEDC timer 2/channel 2, 50 Hz) |
| MPU6050 SDA | GPIO21 |
| MPU6050 SCL | GPIO22 |
| BH1750 + AT24C512N + INA219 SDA (I2C1) | GPIO18 |
| BH1750 + AT24C512N + INA219 SCL (I2C1) | GPIO19 |
| NEO-6M TX → ESP32 RX | GPIO16 / UART2 |
| NEO-6M RX ← ESP32 TX | GPIO17 / UART2 |

MPU6050 alone uses I2C0 on GPIO21/22. BH1750, INA219 and AT24C512N share
I2C1 on GPIO18/19. Both buses run at 100 kHz and have independent mutexes.
Before flashing this pin-map change, turn power off and move the auxiliary
modules' SDA/SCL wires from GPIO21/22 to GPIO18/19. Do not bridge the buses.
Keep a common ground and suitable pull-ups to 3.3 V on each bus; account for
pull-ups already fitted to modules. ESP32 internal pull-ups alone may be too weak.

Default I2C addresses in `BoardConfig.h` assume MPU6050 AD0 low (0x68), INA219
A0/A1 strapped for 0x40, and AT24C512N A0/A1 grounded (0x50); verify the actual
module straps before wiring. BH1750 is probed at 0x23 and then 0x5C.
AT24C512N uses 64 KiB capacity, 128-byte pages, and a 16-bit memory address.
Pin 3 is NC on AT24C512N. The flight recorder keeps the startup, event and
marker slots in place, reads existing records, and uses the rest of the chip
for one larger sample ring. Do not run
I2C pull-ups at 5 V on the ESP32 bus.

After rewiring, test with motor load power disconnected:

1. Monitor should report I2C0 on SDA21/SCL22 and I2C1 on SDA18/SCL19.
2. Confirm MPU6050 and EEPROM are available, and BH1750 lux changes when covered.
   INA219 may remain MISSING until installed; its readings remain unavailable.
3. Tilt the MPU6050 to verify the safety lock, then reset with throttle at zero.
4. Verify EEPROM records can be read after reset and GPS obtains a valid fix.
5. To test bus separation, power off, disconnect auxiliary modules, and restart.
   MPU6050 should still be detected. Restore wiring with power off afterwards.

The INA219 module's current calibration depends on the value printed on its
onboard shunt resistor. Confirm that marking before using current and power
readings; a generic "20 A" module label is not enough to select a safe,
accurate calibration. The fitted module is marked R100 (100 mOhm); the code uses a
3.2 A measurement range (320 mV across the shunt). This is measurement scaling,
not motor current protection or a verified continuous-current rating of the board.
The INA219 PGA is configured for +/-320 mV, with a calibrated current range
of approximately +/-3.2 A. Currents beyond the calibrated range are not valid.
Both bus and shunt ADCs average 64 samples inside the INA219 (configuration
0x3F77), about 34.05 ms each or 68.1 ms per continuous measurement cycle.
This reduces PWM sampling variation without adding a delay to motor control.
Monitor retains its 1 Hz update rate; no multi-second software smoothing is used.
Current output also uses a 35% exponential moving average between valid
samples. A true zero-current sample or reversal of current direction resets
that filter immediately, so an old current is not shown after the relay opens.
Bus voltage uses 4 mV per bit after removing the three status/reserved bits;
current calibration uses 0.04096/(Current_LSB * shunt), and power uses 20 *
Current_LSB. Overflow, incomplete conversions and lost calibration invalidate
the sample. INA219 has no INA226-style device ID register.
The bus voltage is measured at IN- relative to GND. This project's series
orientation is battery `+` -> INA219 `VIN-`, then INA219 `VIN+` -> vehicle/load
input. Firmware reverses the signed current reading so discharge remains
positive for battery estimation; the INA219 is still in series and must carry
all pack current. The chip's maximum bus
input is 26 V even when the configuration selects the 32 V register range.
Keep VCC at 3.3 V for this ESP32 setup; do not connect battery voltage to VCC.
See the [TI INA219 datasheet](https://www.ti.com/lit/ds/symlink/ina219.pdf).
Update `DEMO_INA219_SHUNT_MICRO_OHMS` and
`DEMO_INA219_MAX_CURRENT_MILLIAMPS` in `BoardConfig.h` to match the exact module
before connecting the load. The driver rejects configurations whose maximum
current would exceed the INA219 shunt-voltage range. Battery estimation is
separate from the sensor driver, as described below.

INA219 initialization and each sample's validity are separate. Monitor prints
`INA219=READ_ERROR` with the driver error on a failed read instead of zero volts.
MQTT keeps `power_available` for initialization and adds `power_valid` for the
current sample; invalid voltage/current are JSON `null`. The JNL3 journal stores explicit unknown sentinels and validity flags. Legacy
records remain readable but historical zero records cannot retrospectively be classified.
The current repository does not include the earlier native host-test directory.
Use an ESP-IDF build and the staged hardware checks in this guide to verify I2C,
sensor validity, current sign and recovery.

### Battery SOC / SOH

The installed battery is an 18650 3S pack labelled **10800 mAh**. The user has
confirmed moving INA219 to measure the whole pack; the scope is now PACK.
Verify all load and charging paths cross the sensor before capacity calibration.
Current defaults in `components/board_config/include/BoardConfig.h` are:

| Setting | Default | Meaning |
| --- | --- | --- |
| `DEMO_BATTERY_DESIGN_CAPACITY_MAH` | `10800.0F` | Pack label, not a measured capacity |
| `DEMO_BATTERY_MEASURED_CAPACITY_MAH` | `0.0F` | Unknown; enter a measured usable capacity to calculate SOH |
| `DEMO_BATTERY_CURRENT_MEASURES_WHOLE_PACK` | `1` | Whole-pack measurement confirmed by user; verify wiring and current calibration |
| `DEMO_BATTERY_INITIAL_SOC_PERCENT` | `-1.0F` | No known initial SOC; coulomb-based SOC disabled |

`BatteryEstimator` currently displays a **rough voltage estimate**:
`SOC = clamp(100 * (voltage - 9.6) / (12.6 - 9.6), 0, 100)`.
This linear display scale is not a calibrated Li-ion discharge curve. Load,
temperature, wiring losses and voltage recovery can change the indicated SOC
without a matching change in stored charge. These endpoints are not protection
or discharge-test limits. Verify INA219 IN- is sensing battery-branch voltage,
not a regulated 5 V rail; if an open relay disconnects this sensing point, there
is no usable battery measurement. Zero voltage and failed reads produce unknown
SOC, and samples older than 2.5 seconds are not published as current SOC.

`SOH = clamp(100 * measured capacity / design capacity, 0, 100)` reports only
capacity-based health, not internal resistance or a full battery diagnosis.
Until measured capacity is supplied, Monitor prints `SOH=--` and web shows
unknown. It is never assumed to be 100%. Capacity can be supplied externally or
measured with the explicitly started full-to-empty calibration workflow.
For example, an **externally measured** 8640 mAh against the 10800 mAh label
would give 80%; this is an example, not a measurement of this pack.

To obtain capacity, use a battery analyzer or electronic load suitable for a
3S pack with its proper charger and intact BMS. Measure discharged mAh from a
fully charged pack under the cell/pack manufacturer's specified current and
termination conditions. The generic name "18650" is not enough to select those
conditions. Do not use motor runtime until stall or intentionally trip the BMS
as a capacity test. If you do not have this equipment/specification, leave
measured capacity at zero. Matching test conditions matter when comparing SOH.

Whole-pack counting requires moving/calibrating the sensor so
all charge/discharge current is measured within its rated range, setting the
scope to whole pack, and supplying an independently known initial SOC. Signed
sensor current **before the display EMA** is integrated once per observation;
positive corrected current means discharge. A failed read or gap over 2500 ms
ends continuous counting; recovered readings fall back to voltage estimation
until a new SOC reference is explicitly confirmed. `discharged_mah` is gross
discharge observed since startup (or calibration start), not the
remaining capacity. It is unavailable when configured for motor-only measurement.
Measured capacity and SOC checkpoints are stored in NVS separately from EEPROM.
SOC is not automatically resumed across reset because off-time charge is unknown.
Keep configured initial SOC at -1; use `battery full` after confirming full charge
or `battery resume` only after confirming the saved SOC remains applicable.
Voltage estimation uses a 5-second filter; this reduces noise but does not correct
load sag or turn voltage into an accurate fuel gauge.
See [calibration commands, prerequisites and persistence](docs/battery_calibration.md).

Monitor adds one `BATTERY` line; MQTT/web include method and validity. Existing
Battery estimates are not stored in the journal and do not control the motor or
replace the BMS. See [TI's battery gauging comparison](https://www.ti.com/lit/an/sluaar3/sluaar3.pdf)
for the limits of voltage estimation and charge integration.

The earlier host-test directory is not present in this checkout. The battery
command workflow and bench procedure are documented in
[`docs/battery_calibration.md`](docs/battery_calibration.md).

JNL3 adds UTC seconds from NTP/GPS in reserved bytes 56-59 without increasing record size. Older JNL2/TLM1 records remain readable with unknown UTC. Excel/CSV exports show only time (Vietnam UTC+7); raw UTC is kept internally in EEPROM. Unsynchronized timestamps are blank.

After Wi-Fi obtains an IP, SNTP uses `pool.ntp.org` with `time.cloudflare.com`
and `time.google.com` as backups (`CONFIG_LWIP_SNTP_MAX_SERVERS=3`). Monitor logs
`NTP started`, then `NTP waiting ...` every 30 seconds until a valid NTP reply,
or `UTC synchronized via NTP` with the Vietnam time on success. Waiting is not
proof of DNS failure: Internet access, DNS, and UDP port 123 are troubleshooting
checks. SNTP retries automatically and restarts after a new Wi-Fi IP event.
This logging does not block vehicle control or invent missing timestamps.

The JNL3 flight recorder stores 64-byte CRC-protected records with read-back
verification: 890 unique periodic sample slots (~74 min 10 s at one sample per
5 s), 5 dedicated startup slots, 128 event slots and one persistent protection
marker. The sample ring spans unused physical ranges to preserve the existing
startup, event and marker addresses. INA219 sampling and SOC integration remain
at 1 Hz; periodic EEPROM samples are written once every 5 s. Older firmware
stored each sample twice; the exporter collapses those legacy duplicates while
keeping samples that only remain in the older PRE region. The first MPU loss,
crash or latched fault freezes the sample ring across resets until explicitly
re-armed. Periodic samples stop while frozen; event records can still be saved.
BOOT records identify sessions/reset causes; FIRST_FIX records the first valid GPS
position. Control transitions use a separate event queue. GPS retains last known
position with age and validity; it never substitutes 0,0 for a missing fix.

The first five Excel rows use dedicated STARTUP snapshots (JST1): newest session
first. Time and position fill independently: the first synchronized clock value
is saved even without GPS, and the first valid GPS position is saved when available.
No boot-time estimation is used. Time may differ from the position acquisition time.
If GPS arrives before clock synchronization, time is filled later without changing position.
Flash the updated firmware to start collecting these snapshots; older dumps
without STARTUP entries show placeholders. Periodic/event ring wrap cannot erase
them; the sixth session replaces the oldest snapshot.

Type `eeprom dump` then Enter in Monitor to read CSV; type `eeprom arm` only
after exporting the protected sample history to allow the ring to be overwritten again.
See [the field list, memory map and export guide](docs/eeprom_journal.md).
`python tools/export_eeprom.py monitor.txt -o eeprom.csv` extracts saved Monitor
output into a CSV with decoded states/flags. Existing TLM1 records can be dumped
as LEGACY until overwritten by new logging; initialization does not erase them.
Verify EEPROM address pins, page size and I2C voltage before first use.

Power the potentiometer from 3.3 V and GND; never connect its wiper to 5 V.
The throttle is on GPIO33 / ADC1_CH5. The installed motor is GA25-370; verify its
nameplate voltage and stall current, then drive it through the LR7843 module and
appropriately rated relay contacts. The current prototype connects the 3.3 V /
1 W headlight LED directly to GPIO25 via P1. **Disconnect that LED before testing
with power.** Use GPIO25 as the PWM input to a suitably rated current-limited
driver, and power the LED through that driver. GPIO26 HIGH commands relay ON
through C1815.

Use the 3S pack's BMS and a charger intended for 3S Li-ion packs (12.6 V
termination). Fuse the battery output near the pack. The LM2596 is for the
low-voltage electronics supply, not for powering the motor or headlight.

## Adaptive headlight with MG90S

The separate MG90S-only test project is not included in this checkout. The
integrated servo uses GPIO27; the safe bench check is described below.

Use a positional MG90S, not a continuous-rotation servo. The implementation lives
in `components/headlight_controller/AdaptiveServo.cpp`; the control task updates
it from the same MPU6050 sample used for crash detection. It uses independent
LEDC timer 2/channel 2 at 50 Hz and 16-bit resolution, leaving motor and lamp
PWM timers unchanged. The pulse mapping matches the successful `mg90s_bench` test; the 20..160 command range requires checking mechanical clearance and calibrating actual shaft angles.

| MG90S lead (verify markings on your servo) | Connection |
| --- | --- |
| Orange/yellow, signal | ESP32 GPIO27 |
| Red, supply | Separate regulated servo supply around 5 V, suitable for its starting/stall current |
| Brown/black, ground | Servo supply ground and ESP32 GND |

Do not power the servo from ESP32 3V3, a GPIO, or the 3S battery directly. With
ESP32 on USB, connect only the external servo supply's ground to the ESP32;
do not join its positive rail to ESP32 3V3/VIN. Turn power off before rewiring.
Given the earlier overheated board, use a verified working kit and keep the
suspected damaged I2C modules disconnected during initial servo tests.

Defaults in `BoardConfig.h`:

- Center command 90 degrees; range 20..160 degrees. Mapping uses 500..2500 us
  for nominal 0..180 degrees (relative -90..+90, center 0), giving an operating pulse range of approximately 722..2278 us around
  1500 us. Actual angle depends on the servo; calibrate without forcing stops.
- Gain 1, direction -1, zero offset 0 degrees; center entry at 0.5 degrees,
  exit at 1 degree, 40 ms servo filter, maximum command rate 50 degrees/second.
- MPU mounted X forward, Y lateral, Z up: accelerometer roll is `atan2(ay, az)` and gyro X supplies roll rate.
  `DEMO_MPU_ROLL_USE_Y=0` uses X as the lateral axis for a different mounting.
  `DEMO_SERVO_DIRECTION` selects the physical compensation direction; `DEMO_SERVO_ROLL_ZERO_DEG` corrects
  the stationary mounting offset without changing the crash threshold.

Start with motor power disconnected, servo horn/lamp detached and the MPU flat.
After initialization, install the horn so the lamp faces forward at the center
command. Orient the servo shaft along the vehicle longitudinal axis for lamp
roll compensation, not vertically for yaw steering.
Mount only a lightweight lamp supported without forcing the servo shaft.
Tilt the MPU slowly in both directions below 60 degrees and check the Monitor's
`SERVO TRACKING | roll=... | cmd=...` line once per second.
Reverse the direction setting if the lamp turns the wrong way. Return flat and
verify centering. A missing/failed MPU sample, non-finite roll, roll magnitude
at least 60 degrees, or latched safety fault commands a smooth return to center.
After a crash lock, place the MPU upright, return throttle to zero and reset.
PWM errors stop servo pulses and log UNAVAILABLE; reset is required to retry.

There is no servo position or power feedback: TRACKING means PWM commands are
being generated, not that the servo is physically connected. On startup the
center pulse can move an off-center servo immediately; do the first test with
the horn detached. Lamp and servo commands are published in the `lighting`
object on `vehicle/telemetry` and shown on the dashboard, as well as Monitor.
Selected lamp/servo command fields are also stored in the JNL3 journal. The headlight follows BH1750 and blinks on a safety fault.
Servo movement is independent of ambient light, so it can be tested in daylight.

This is a bench prototype based on accelerometer roll. Vehicle acceleration
affects this estimate; it does not predict a bend before the vehicle leans, and
one horizontal servo does not also correct beam roll. Dynamic vehicle use needs
validated orientation estimation and optical/mechanical calibration.

The earlier host-test directory is not present in this checkout. Physical servo
travel, direction, centering and supply stability require the bench test below.

## Build in VS Code

GPS diagnostics use UART2 RX16 (GPS TX), TX17 (GPS RX), 9600 baud. The Monitor
prints `GPS UART status=...` once per telemetry snapshot, with cumulative byte,
checksum-valid sentence and rejected-line counts. `rx_age`/`nmea_age` are ages
in milliseconds; -1 means never received. UART initialization alone does not
prove a module is connected. See `web/README.md` for each diagnostic state.
These fields travel in copied network snapshots; JNL3 stores position validity
and age rather than all UART diagnostics. A GGA quality of zero or an RMC void status invalidates the current
fix, and fixes expire after 5 seconds without a valid position update. GGA's
satellite count reports satellites used in the fix, not all satellites visible.

The earlier host-test directory is not present in this checkout. Validate GPS
UART wiring, NMEA validity, stale-fix expiry and outdoor fix acquisition using
the Monitor diagnostics; this does not replace an antenna or reception test.

1. Open this `software` directory as the ESP-IDF project (not the repository
   parent directory).
2. Use ESP-IDF 5.5.5 and select target `esp32`. `sdkconfig.defaults` selects
   this target and 4 MB flash for a fresh build; the connected ESP32 flash was
   detected as 4 MB, so rebuild after this setting changes the image header.
3. Run **ESP-IDF: Build your project**.
4. Connect the hardware, keep the driven wheel raised, then flash and monitor.

Generated `build/`, local `sdkconfig`, and editor-specific settings are
intentionally not shared. Each collaborator generates their own build and
`sdkconfig` from the committed defaults.

## Safety and known limitations

### Sensor failure handling and checks

- Total tilt is 0..180 degrees, including an upside-down MPU. Tilt >=60 degrees
  must persist for 200 ms; a failed read breaks that confirmation interval.
- All four I2C modules use the new ESP-IDF master driver through BoardI2c.
  Device handles are cached per bus/address under the existing bus mutex.
  No legacy I2C driver is installed. See the [ESP-IDF I2C guide](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32/api-reference/peripherals/i2c.html).
- Runtime MPU reads use a 30 ms transaction timeout and do not wait for the
  dedicated bus mutex. The first failure stops PWM/relay and enters `SENSOR_WAIT`.
  Three good readings spanning at least 40 ms are required to recover, within
  200 ms of the first failure. Recovery returns to `LOCKED`, requiring throttle
  <=2% on a valid control sample; it never automatically resumes motor power.
- Failure to recover by the deadline latches `FAULT_LOCKED`. MPU reads then
  pause until reset, while lamp warning, servo centering and telemetry continue.
  Logs and motor MQTT payload include `fault_reason`. The read deadline is not
  a guarantee of physical relay release time or recovery of damaged hardware.
- Timed-out buses wait at least 20 ms (MPU) or 100 ms (AUX) before another
  transaction. There is no busy retry/reset loop. Control skips missed periods
  instead of issuing catch-up reads, and runs on core 1 on dual-core ESP32.
  Watchdogs remain enabled with their existing timeouts.
- BH1750 read failures invalidate lux (`-1`) and command full lamp brightness
  on that update. Successful subsequent reads restore automatic brightness.
  Safety-fault blinking still takes priority.
- MQTT adds `mpu_valid`, `eeprom_write_ok` and `crash_latched`. Initialization
  flags retain their old meaning; invalid MPU tilt is JSON `null`. EEPROM write
  status describes the storage task's latest result; JNL3 writes include read-back verification.
- The JNL3 journal stores the latched crash flag, fault/state and event kind.
  Legacy TLM1 byte 29 is still decoded for old records. The new writer uses a
  distinct magic and layout; old firmware cannot decode JNL3. Power loss before
  a queued event is committed can still lose that event.
The earlier host-test directory is not present in this checkout. I2C failure
recovery, EEPROM persistence and protected-history behavior therefore need to be
verified on hardware using the documented Monitor commands and exported logs.

After flashing, look for `I2C0 new master driver` / `I2C1 new master driver`.
With motor power disconnected, test startup and repeated Wi-Fi reconnects.
An isolated MPU error should log `MPU RECOVERING`, then `MPU RECOVERED` and
require zero throttle again. A persistent failure must keep relay/PWM off,
show a repeating lock reason and avoid repeated MPU reads. To simulate unplugged
hardware, power down before changing wiring; do not short SDA/SCL for testing.
If an interrupt watchdog panic recurs, capture the complete new backtrace;
the previous legacy-driver backtrace cannot prove the new driver is fault-free.

If the normal build cache contains a Windows GCC compiler or a missing
`CMakeFiles/rules.ninja`, use a clean, isolated directory from an ESP-IDF terminal:
`idf.py -B build/verified build`. Flash that same build with
`idf.py -B build/verified -p COM9 flash monitor` (replace COM9 as needed).
In VS Code set `idf.buildPath` to `${workspaceFolder}/build/verified` to use it
for Build/Flash as well. Keep generic CMake Tools builds out of this directory.

The tilt estimate uses only the accelerometer, so vibration and motor
acceleration can produce inaccurate readings. The threshold and behavior are
for a bench demo only. Test with a current-limited supply where possible and
verify the relay's de-energized state before connecting the motor.

Before a hardware test, review pin assignments, relay polarity, driver ratings,
and the physical emergency cut-off. Do not use this prototype on a road-going
vehicle.

## Sharing this workspace with Git

Commit source files, component CMakeLists, Kconfig.projbuild, README,
.gitignore and sdkconfig.defaults. Keep all component folders for integration;
not being initialized by the current main does not make a module obsolete.
The portable .clangd and .vscode/launch.json are optional editor helpers.

Do not commit build/, build-backup-*/, .cache/, sdkconfig, sdkconfig.old,
local credentials or machine-specific VS Code settings. These remain local.
Use ESP-IDF build commands rather than generic CMake/MinGW configuration in
this workspace to avoid conflicting build generators.

Before sharing, run `git diff --check`, build using ESP-IDF, and review
`git status --short` and `git diff`. Configure each developer's Wi-Fi and
broker settings locally through menuconfig. Hardware test results apply to
the current motor bench setup; the other modules still need integration tests.

Confirm compensation direction on the actual mounting: a left lean must tilt the
lamp right. The numerical negative sign alone does not establish physical left/right.
The servo shaft must be aligned to allow lamp roll compensation, rather than yaw steering.
