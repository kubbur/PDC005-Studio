<img src="src/AppIcon.svg" width="78" align="right" alt="PDC005 Studio icon">

# PDC005 Studio

Read and configure a WITRN PDC005 USB-C to DC cable on macOS. Save profiles for different devices, check the power options recorded by the cable, and verify settings after a write.

**[Download PDC005 Studio 1.2.0 for Mac](downloads/PDC005-Studio-1.2.0.zip?raw=1)** · [SHA-256](downloads/PDC005-Studio-1.2.0.zip.sha256) · [User guide](docs/User-Guide.txt) · [Build from source](#build-from-source)

| | Support |
|---|---|
| Mac | macOS 12 or later, Apple silicon and Intel |
| Cable | WITRN PDC005.DFU 140 W, firmware v1.1, USB ID `0716:5105` |
| Voltage | 5–28 V custom, or 5, 9, 12, 15, 20 and 28 V fixed |
| Current | Auto or a request from 0.05 to 5.00 A |
| Profiles | Up to 100 custom profiles on your Mac, with JSON import and export |

> [!IMPORTANT]
> **Disconnect the barrel plug from your equipment before programming.** A verified write confirms the settings stored on the cable. Measure the output voltage and polarity on the intended power source before connecting any equipment.

## Try it without a cable

Unzip the download and open **PDC005 Studio.app**. Choose **Try demo** to explore sample power sources and **Preview write** to simulate the seven programming steps. **Cable → Test Confirmation** checks the native confirmation controls without programming a cable.

The app uses macOS system frameworks. It needs no additional drivers, Python runtime or network connection. The downloadable build is ad hoc signed and has no Apple notarization. macOS may block it. See [Apple's guidance on opening apps](https://support.apple.com/en-us/102445) or build locally.

## Configure a cable

1. Leave the DC plug disconnected, close any other cable utilities and connect one supported cable directly to the Mac.
2. Choose **Read cable** (⌘R). Compare the saved settings with the input rating of your device. Reading replaces your editor draft.
3. Pick a profile or edit the voltage, current request, E-Mark and EPR settings. Open **Guide** for an explanation of each control.
4. Select **Review write**. Check the old and new settings before confirming. Keep USB connected until the result appears.
5. Expect **Write verified** after both readbacks match. If verification fails, keep the equipment disconnected and read the cable again. **Details** (⌘I) shows the raw record and advertised charger profiles.

Writing erases and replaces the settings page. Losing power can corrupt settings. The app checks the connected cable and the first 1 KiB of the expected settings region before unlocking. The physical erase size has not been independently confirmed.

## Choosing a power source

- **Current.** Auto lets the cable negotiate. If a power bank cannot supply a manual request at the selected voltage, output may fall back to 5 V. Some sources ignore the request. A current request provides no reliable overcurrent protection.
- **Charger history.** The graph shows capabilities cached by the cable. They may belong to an earlier port or charger. The app does not measure live voltage, current or polarity.
- **Higher voltages.** The editor requires E-Mark for requests above 3 A and both E-Mark and EPR above 20 V. Every connector and the receiving device must be rated for the selected output.

## Profiles

Choose **Save profile** to store settings on the Mac. Use **Profiles → Export Profiles** to share one or more profiles. Personal notes are optional. **Import Profiles** lets you preview the file, select entries and resolve name conflicts without replacing existing profiles. Importing leaves the cable untouched.

| Built-in device | Target | Current | E-Mark | EPR |
|---|---:|---|---|---|
| QRP Labs QMX, 9 V build | 9.00 V | Auto | Off | Off |
| QRP Labs QMX, 12 V build | 12.00 V | Auto | Off | Off |
| Xiegu X6200 | 13.80 V | Auto | On | Off |

**Check your QMX build first.** Applying 12 V to the 9 V version can damage its final amplifier. The voltage guard applies while the corresponding built-in QMX preset is selected. Generic and custom profiles have no device-specific guard.

## Build from source

On macOS with Apple's Command Line Tools installed, run this from the repository root.

```sh
./build-mac.sh
```

The script runs the protocol, simulated USB and profile-storage tests, then builds both architectures, signs the app locally and verifies its signature. It prints the path to the new build directory. No cable is needed.

### Test coverage

Version 1.2.0 was cross-compiled. Tests covered simulated USB reads, writes and interruptions, profile persistence, file exchange and the interface. The native Mac dialogs, local macOS build script and live hardware writes remain unverified for this build.

When reporting an issue, include the app version, macOS version, cable firmware and the last step shown. Remove personal information before posting a report.

## References

- [WITRN PDC005 documentation](https://www.witrn.com/?p=3346)
- [USB-IF overview of USB Power Delivery](https://usb.org/usb-charger-pd)
- [k96e/PDC005_Config](https://github.com/k96e/PDC005_Config/tree/6fa0f986d93f47e154ef14516d3564ab849f621c) for the USB protocol description and reference bytes
- [QRP Labs QMX assembly manual](https://qrp-labs.com/images/qmx/manuals/assembly_1_04r.pdf) and [Xiegu X6200 manual](https://www.randl.com/man2/xiegu/x6200.pdf)

PDC005 Studio is an independent utility.
