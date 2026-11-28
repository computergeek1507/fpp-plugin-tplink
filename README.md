# fpp-plugin-tplink
FPP TP-Link(Kasa) Plugin

Add Plugin URL to FPP
https://raw.githubusercontent.com/computergeek1507/fpp-plugin-tplink/main/pluginInfo.json

## Switching plugs from a sequence

A start channel means the sequence owns the plug. When a playlist starts, the plug is sent the channel's state on the very first frame (so a channel at 0 turns it off right away, not 30 seconds in). After that the plugin sends a command only when the on/off state changes.

In more detail, for TPLink Switch/Plug, Tasmota Switch and KasaKLAP Switch entries:

- A channel value of 127 or more means on. Below 127 means off.
- The plugin sends a command only when the on/off state changes. Holding the channel steady sends nothing more.
- When a playlist starts, the first frame always sends, so a channel at 0 turns the plug off immediately. After that first send, only changes are acted on.
- Each plug has one sender, so the sequence's commands to a plug never overlap and always arrive in order. If a plug does not answer, the plugin retries the latest state for up to 2 minutes, waiting longer each time (up to 8 seconds between tries), then gives up and says so in the log. A newer state from the sequence replaces the one being retried, is sent straight away, and gets 2 minutes of its own.
- Leave the start channel at 0 for plugs you control with commands (playlist lead-ins, Home Assistant).

The commands (TPLink Set Switch, TPLink Toggle Switch, TPLink All Switches On, Off and Toggle) work as before.

## Tapo devices

Tapo plugs, power strips and bulbs, and newer Kasa models that use TP-Link's SMART commands, are added as **KasaKLAP Switch** or **KasaKLAP Light** (called Tapo Switch/Tapo Light in earlier versions; existing entries keep working). They are controlled directly over the local network (TP-Link's KLAP protocol on port 80), with no cloud and no Python. Commands take a few tens of milliseconds once a session is open; the session is kept and reused for hours.

- Enter your TP-Link ID (the email and password you use in the Kasa or Tapo app) once, under **Kasa/Tapo Account** on the plugin's settings page. Every Tapo device, and every Kasa device on KLAP, uses it.
- The password itself is not stored. The plugin keeps only the hash of the email and password that the devices check during login (`TapoAuthV1`/`TapoAuthV2`), so the Tapo account password never sits on the FPP box or in its backups. The hash still lets FPP control your devices on the local network, so treat backups as you would any device credential.
- Newer Tapo firmware only allows local control after you turn on **Third-Party Compatibility** in the Tapo app (Me → Third-Party Services).
- For a power strip, set the Plug ID to the outlet number (1, 2, 3...). Plug ID 0 switches the whole strip.
- Devices on old firmware that predates KLAP are not supported; update their firmware in the Tapo app.

### Kasa devices on KLAP

Some Kasa plugs and bulbs (for example HS100 hardware 4.1 or KP125M) closed the old TCP 9999 port in a firmware update and now take their usual commands over KLAP. Add them as **TPLink Switch/Plug** or **TPLink Light** as usual: when port 9999 refuses the connection, the plugin switches that device to KLAP by itself and logs it. These devices log in with the account entered under **Kasa/Tapo Account**, or with the Kasa factory default if they still accept it.

## Discovery

**TPLink - About → Run Discovery** finds Kasa and Tapo devices and adds them to the config with one click.

- It broadcasts both of TP-Link's discovery probes: the old Kasa one (UDP 9999) and the TDP one Tapo and newer Kasa devices answer (UDP 20002/20004).
- **Scan addresses one by one** also sends those probes to every address on this FPP's own networks, plus any range you type (`192.168.20.0/24`, `10.0.0.20-80`, single addresses). Use it when devices are missing. Mesh Wi-Fi and some access points drop broadcasts, and a router never passes a broadcast to another subnet or VLAN, but a probe sent to one address still gets through. A scan covers at most 4096 addresses.
- Tapo devices, and Kasa devices on KLAP, don't give their name in the discovery reply. Discovery logs in to each one with the **Kasa/Tapo Account** (or the factory default account) and reads its name, and for a power strip its outlets and their names. A strip gets an **Add N outlets** button, one entry per outlet. If the login fails, the Name column says why: wrong account, or a device still on the factory account.
- Added entries keep the device's **MAC address** and name. When the router later gives a device a new IP, discovery matches it by MAC, shows **Moved from …**, and **Update IP** fixes every entry for it. Entries added before this version can pick up their MAC with **Remember MAC addresses**.
- Configured devices that didn't answer are listed under **Not found**.

The Config page has a Name column for labelling entries. The MAC is kept on the entry but not shown.

## Tests

The flip rule, the per-plug sender and the Kasa protocol code live in `src/core` and build without FPP. `make -C tests` builds and runs their unit tests on macOS or Linux, against a fake plug on 127.0.0.1.

`tests/run_tapo_tests.sh` builds the native Tapo client tests and runs them against `tests/fake_tapo.py`, a fake Tapo device whose KLAP side is python-kasa's own code (`pip install python-kasa` first).
