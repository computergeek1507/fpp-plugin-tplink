# fpp-plugin-tplink
FPP TP-Link(Kasa) Plugin

Add Plugin URL to FPP
https://raw.githubusercontent.com/computergeek1507/fpp-plugin-tplink/main/pluginInfo.json

## Switching plugs from a sequence

A start channel means the sequence owns the plug. When a playlist starts, the plug is sent the channel's state on the very first frame (so a channel at 0 turns it off right away, not 30 seconds in). After that the plugin sends a command only when the on/off state changes.

In more detail, for TPLink Switch/Plug and Tasmota Switch entries:

- A channel value of 127 or more means on. Below 127 means off.
- The plugin sends a command only when the on/off state changes. Holding the channel steady sends nothing more.
- When a playlist starts, the first frame always sends, so a channel at 0 turns the plug off immediately. After that first send, only changes are acted on.
- Each plug has one sender, so the sequence's commands to a plug never overlap and always arrive in order. If a plug does not answer, the plugin retries the latest state for up to 2 minutes, waiting longer each time (up to 8 seconds between tries), then gives up and says so in the log. A newer state from the sequence replaces the one being retried, is sent straight away, and gets 2 minutes of its own.
- Leave the start channel at 0 for plugs you control with commands (playlist lead-ins, Home Assistant).

The commands (TPLink Set Switch, TPLink Toggle Switch, TPLink All Switches On, Off and Toggle) work as before.

## TP-Link plugs and strips: one type for Kasa and Tapo

Every TP-Link plug and power strip, Kasa or Tapo, is added as **TPLink Switch/Plug**. The first time the plugin talks to it, it works out how, and remembers for that IP address until FPP restarts:

1. the old Kasa commands on TCP 9999 (no account needed),
2. the same commands over KLAP, for Kasa firmware that closed port 9999 (for example HS100 hardware 4.1, newer EP40s), or
3. the newer SMART commands over KLAP, for Tapo plugs and strips and newer Kasa models (KP125M, EP25 2.6+).

Entries saved as KasaKLAP Switch or Tapo Switch by earlier versions keep working and show as TPLink Switch/Plug. In FPP commands the switch types `kasaklap` and `tapo` still work and mean the same as `tplink`.

## Tapo devices and KLAP

Tapo bulbs, and Kasa bulbs that use TP-Link's SMART commands, are added as **KasaKLAP Light** (called Tapo Light in earlier versions). Plugs and strips use TPLink Switch/Plug, above. KLAP devices are controlled directly over the local network (TP-Link's KLAP protocol on port 80), with no cloud and no Python. Commands take a few tens of milliseconds once a session is open; the session is kept and reused for hours.

- Enter your TP-Link ID (the email and password you use in the Kasa or Tapo app) once, under **Kasa/Tapo Account** on the plugin's settings page. Every Tapo device, and every Kasa device on KLAP, uses it.
- The password itself is not stored. The plugin keeps only the hash of the email and password that the devices check during login (`TapoAuthV1`/`TapoAuthV2`), so the Tapo account password never sits on the FPP box or in its backups. The hash still lets FPP control your devices on the local network, so treat backups as you would any device credential.
- Newer Tapo firmware only allows local control after you turn on **Third-Party Compatibility** in the Tapo app (Me → Third-Party Services).
- For a power strip, set the Plug ID to the outlet number (1, 2, 3...). Plug ID 0 switches the whole strip.
- Devices on old firmware that predates KLAP are not supported; update their firmware in the Tapo app.

### Kasa bulbs on KLAP

Some Kasa bulbs closed the old TCP 9999 port in a firmware update and now take their usual commands over KLAP. Add them as **TPLink Light** as usual: when port 9999 refuses the connection (or stops answering), the plugin switches that device to KLAP by itself and logs it. These devices log in with the account entered under **Kasa/Tapo Account**, or with the Kasa factory default if they still accept it.

## Tests

The flip rule, the per-plug sender and the Kasa protocol code live in `src/core` and build without FPP. `make -C tests` builds and runs their unit tests on macOS or Linux, against a fake plug on 127.0.0.1.

`tests/run_tapo_tests.sh` builds the native Tapo client tests and runs them against `tests/fake_tapo.py`, a fake Tapo device whose KLAP side is python-kasa's own code (`pip install python-kasa` first).
