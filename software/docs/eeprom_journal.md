# EEPROM journal

The vehicle firmware uses the AT24C512N as a 64-KiB, 1024-slot journal. Each
slot is 64 bytes and contains a CRC-protected record. Periodic samples are
written every 5 seconds and read back after writes.

## Slot allocation

| EEPROM slots | Use | Capacity |
|---|---|---:|
| 0-314 | Periodic sample ring, first section | 315 samples |
| 315-319 | Startup snapshots | 5 sessions |
| 320-447 | Event ring | 128 events |
| 448-510 | Periodic sample ring, second section | 63 samples |
| 511 | Persistent frozen/armed marker | 1 slot |
| 512-1023 | Periodic sample ring, final section | 512 samples |

The three sample sections form one circular ring with 890 unique slots. At one
sample per 5 seconds this retains about 74 minutes and 10 seconds. The split
layout keeps the existing startup, event, and marker addresses unchanged. The
firmware recognizes old JNL2/JNL3 and legacy records when scanning the chip.
Older firmware wrote a sample to both the 315-slot ring and the PRE ring; the
export tool now collapses matching session/sequence samples into one row while
retaining older samples that only remain in the PRE section.

## Incident behavior

The first MPU loss, crash, or latched fault freezes the complete sample ring.
The marker survives reset, so later boots do not overwrite the protected
history. Event records may continue to be appended, but periodic samples stop
until the user exports the EEPROM and sends `eeprom arm` in the serial monitor.
After re-arming, new samples resume at the next ring slot and eventually replace
the oldest samples. Startup snapshots and the event ring remain independent.

## Export

In the ESP-IDF monitor, type `eeprom dump` followed by Enter and save the full
monitor output. Then run:

```powershell
python tools/export_eeprom.py monitor.txt -o eeprom.csv
```

The exporter keeps one periodic sample per session and sequence. Events remain
separate records. Always export before `eeprom arm` if the protected incident
history is needed.
