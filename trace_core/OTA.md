# TRACE Core signed BLE updates

Bench preview for 16 MiB ESP32-S3 TRACE Core. Use an isolated spare with stable power. Keep the engine off. Neither client checks vehicle motion or supply voltage. This profile requires physical access for each update. A nearby central could occupy the maintenance connection or submit a signed image of the same or a newer build. Use a controlled environment. There is no client pairing, confidentiality guarantee or hardware secure boot. No eFuse changes are required.

## Build in the ESP-IDF environment

Keep a dedicated RSA-3072 signing key outside source control, build outputs and the website. Restrict its file permissions. Back it up securely. The running image establishes the signer for subsequent updates. Use separate keys for test and production and reserve this key for this hardware and layout.

From trace_core in PowerShell, set TRACE_KEY to an absolute PEM path. Generate a new development key only for a new fleet with `python -m espsecure generate-signing-key --version 2 $env:TRACE_KEY`. Never replace the key for an existing fleet.

```powershell
New-Item -ItemType Directory -Force build-signed
'CONFIG_SECURE_BOOT_SIGNING_KEY="' + $env:TRACE_KEY.Replace('\','/') + '"' | Set-Content build-signed/key.defaults -Encoding ascii
$defaults = 'sdkconfig.defaults;sdkconfig.ota.defaults;build-signed/key.defaults'
idf.py -B build-signed -D "SDKCONFIG=$PWD/build-signed/sdkconfig" -D "SDKCONFIG_DEFAULTS=$defaults" -D PROJECT_VER=1 build
Copy-Item build-signed/trace_core.bin build-signed/1.bin
idf.py -B build-signed -D PROJECT_VER=2 build
python tools/ota_package.py build-signed --baseline build-signed/1.bin --key $env:TRACE_KEY
```

Check each command before continuing. Use the same bootloader and partition layout for both builds. Increment PROJECT_VER for every new signed image. The default USB build remains separate. Never use its flash arguments on a migrated board.

## One-time USB migration on a spare

1. Confirm a 16 MiB board with an unencrypted, stock partition table. Record the board identity, calibration and current software. Use the correct serial port in place of PORT. Back up the entire flash twice with `python -m esptool --chip esp32s3 --port PORT read-flash 0 0x1000000 backup.bin` using distinct filenames. Check the SHA-256 values match. Keep backups private.
2. Extract the local bench USB ZIP into a clean folder. Review flash_args. Bootloader starts at 0, table at 0x8000, first app at 0x10000 and OTA selection at 0x810000. NVS at 0x9000 and PHY at 0xf000 stay in place. Both application slots are 4 MiB. Never erase the whole flash for migration.
3. Only on the prepared spare, from that folder run `python -m esptool --chip esp32s3 --port PORT write-flash "@flash_args"`. Verify calibration, BLE and IMU operation on build 1. Keep USB recovery available. To restore the original unencrypted spare use the verified full backup at offset 0 on that same board.
4. Hold FUNC at power-up until STAT lights after two seconds, then release. Slow blinking means armed for up to three minutes. Stop recording, connect in TRACE Connect, open Firmware, choose local file and select the signed 2.bin from the bench folder. Keep the app open. Fast blinking indicates receipt. Disconnect or cancel before finalization to abort. After 15 seconds without data Core abandons a partial upload. Start again from zero.
5. Check build 2 in normal operation after reconnecting. First boot requires NVS, BLE sync and fresh IMU samples, without a GNSS fix or live CAN traffic. Confirm rollback separately by interrupting a pending test boot before confirmation. Verify the prior build, calibration and telemetry. Test both clients, power loss during transfer, cancel, corrupt image, alternate signer and downgrade rejection before publishing.

## Reinstalling a build

From Core build 5, Connect asks for confirmation when the selected build matches the running version. A reinstall uses opcode 8 for acknowledged writes or 9 for block transfers, with the same length and target fields as opcodes 1 and 5. Core accepts only equal versions for 8 and 9 and strictly newer versions for 1 and 5. Every path checks the signed image and project before switching slots. The app write leaves NVS intact. Connect prompts are local UI controls, not authentication of the BLE central.

## Fast block transfers

The optional characteristic ending in 0003 adds writes without response and notifications. The control protocol stays at version 1 for compatibility. Connect uses the original flow if this characteristic is absent or the negotiated MTU is below 168. Only maintenance mode allocates the block buffer and queue. The main task handles flash while the BLE host queues packets.

Subscribe to 0003 before sending opcode 5 on 0002 with the same size and build fields as opcode 1. Send one 4096-byte block at a time on 0003. Each opcode 6 takes a uint32 absolute offset and up to min(239, MTU − 8) bytes. End the block with opcode 7, uint32 base offset and uint32 CRC-32/ISO-HDLC over the block. The board notifies the base and next durable offset after the flash write. An unchanged offset requests a retry. If the notification times out after two seconds, read the control offset before retransmitting. Allow three retries. Finish and cancel still use opcodes 3 and 4.

On the COM10 bench unit, one Windows Bleak run at MTU 247 transferred and verified 724,992 bytes in 63.234 seconds with no retries, compared with 990.3 seconds for the original protocol. These measurements exclude discovery, reconnect and reboot. They do not measure native Android or Windows app throughput.

## Protocol v1

The service UUID is 54524345-4112-49a3-8142-dead00000001. The read/write characteristic ends in 0002. All integers are little endian. Reads return four uint32 values for protocol, current build, state and bytes written. States 0 through 6 mean normal, armed, receiving, verifying, rebooting, failed and trial boot.

Writes use ATT responses. Opcode 1 takes uint32 size and build. Opcode 2 takes uint32 absolute offset then up to min(239, MTU − 8) bytes. Clients check committed offsets every eight packets. Opcode 3 finalizes and opcode 4 aborts. The board verifies the signed image, project and requested build before changing the boot slot. Cancellation after finalization cannot undo a boot selection.

The packager creates a local development feed and numeric BIN under build-signed/bench. Keep the USB kit offline. After hardware acceptance, publish immutable BIN files before the matching HTTPS feed at /ota/development.json or /ota/stable.json. The feed carries available, channel, build, size and sha256. HTTPS and SHA-256 protect distribution integrity. Only the device verifies the firmware signer. Never publish keys, backups or local configuration.
