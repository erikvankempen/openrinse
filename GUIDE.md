# OpenRobert setup guide

This guide takes a compatible Daan Tech Bob dishwasher from stock firmware to a working
OpenRobert installation connected to your home Wi-Fi and web UI.

> **Read this first**
> - OpenRobert is an independent fork of the openrinse project and is not affiliated with or endorsed by
>   Daan Tech. Installing it may void the dishwasher manufacturer's warranty.
> - Follow the hardware steps carefully: unplug the dishwasher before opening the front cover, and
>   never connect 5 V to the ESP32 debug header.
> - Keep the private backup created by the installer. It is the only way to restore the original stock
>   firmware later.
> - Screenshots in this guide show sample data (host names, IP addresses, prices and values are examples).

## 1. What you need

**Dishwasher and compatibility**

- A Daan Tech Bob dishwasher with a supported controller combination:
  - ESP32 firmware 8.0.2, 8.0.3 or 10.2.2 and board revision **V2.4**
  - STM32 firmware 4.0.3, 4.0.6 or 6.1.1
- Early V1.1 boards and ESP32 6.1.x units are not supported because they do not have a working STM32
  update path. The installer identifies the versions automatically; see the
  [README status section](README.md#status) for the latest list.
- Some early units can be upgraded with a newer controller kit ("Kit Evolution V10").

**Hardware and computer**

- A computer with a desktop Chromium browser: **Chrome, Edge, Brave or Opera**. Safari and Firefox do
  not support Web Serial.
- A **3.3 V USB-UART adapter** (for example FT232, CP2102, CH340 or a supported dev board such as a
  Raspberry Pi Pico). It must use **3.3 V logic and must not put 5 V on its data pins**.
- Jumper wires and a fine soldering iron, or a way to make temporary reliable connections to the debug
  header. A small 2.54 mm header can help, but soldering temporary wires is recommended.
- Small screwdriver set to remove the dishwasher front cover.
- Your home Wi-Fi network name and password. The ESP32 is a **2.4 GHz** radio: use a 2.4 GHz SSID
  (not a 5 GHz-only network). The network must be reachable during first-time setup.
- On Windows, install the USB-UART driver for your adapter; **Zadig** is recommended if the adapter is
  not detected.
- A phone with a camera to scan the setup QR code on the dishwasher screen.

## 2. Open the dishwasher and connect the UART adapter

1. **Unplug the dishwasher from the mains.** Do not work on the board while it is powered.
2. Remove the front cover so the back of the display/controller board is visible. The beginning of the
   official teardown video shows the panel removal:
   [vimeo.com/1017558628](https://vimeo.com/1017558628). Stop once the board is exposed. Leave the
   internal board connectors plugged in.
3. Find the debug header on the display board and check the board revision printed nearby (for example
   `V2.4`). Only **V2.4** is supported.
4. Wire the 3.3 V USB-UART adapter to the debug pads:

   | Board debug pad | USB-UART adapter |
   |---|---|
   | GND | GND |
   | TXD0 | RXD |
   | RXD0 | TXD |
   | GPIO0 | GND (yellow jumper) |

   - Connect **TXD0 to adapter RXD** and **RXD0 to adapter TXD** (TX and RX cross over).
   - Leave the adapter's 3.3 V/VCC output **unconnected**: the dishwasher powers the board. Only GND,
     TX and RX go between the adapter and the board.
   - Fit the **GPIO0–GND jumper (yellow wire)** and leave it connected for the whole installation.
     Holding GPIO0 low keeps the ESP32 in ROM bootloader mode.

   ![Display board debug header wired to a 3.3 V USB-UART adapter](docs/guide/board-wiring.svg)

   *Wiring diagram: GPIO0 to GND jumper, GND to GND, board TXD0 to adapter RXD, board RXD0 to adapter
   TXD. Do not connect adapter power to the board.*

5. Connect the USB-UART adapter to your computer.
6. **Only now plug the dishwasher back in.** The screen should stay blank: this is expected because
   the GPIO0 jumper holds the ESP32 in bootloader mode.

> If the display shows anything other than blank, check the GPIO0–GND jumper and the wiring before
> continuing. If the adapter gets hot, unplug it immediately.

## 3. Install OpenRobert with the web installer

Open the [OpenRobert web installer](https://erikvankempen.github.io/openrobert/) in Chrome or Edge on
the computer. The installer handles the backup, firmware download, flashing and verification in the
browser; nothing is sent to a cloud service.

![OpenRobert web installer: Prepare step](docs/guide/installer-prepare.png)

1. **Prepare**
   - Enter the board revision printed on the board: `V2.4`.
   - Choose **Backup and install**.
   - Under **Version**, keep **Latest release** selected (or choose local firmware files if you are
     installing a specific build).
2. **Connect**
   - Keep baud rate at **115200** unless you have a known high-quality adapter (Pi Pico and good
     FT232/CP2102 adapters can use a higher rate).
   - Click **Select port and connect**, pick the USB-UART port and wait for the bootloader to answer.
     - Windows: if no port appears, install the adapter driver with Zadig.
     - Linux: make sure your user can access the serial device (for example the `dialout` group).
3. **Backup and recon**
   - Click **Start backup**. The installer downloads a temporary tool called *stubby* into ESP32 RAM,
     activates the screen, backs up the STM32 flash/option bytes and the complete ESP32 flash, and
     identifies the stock versions.
   - Save both generated files:
     - `openrobert-<date>-<time>-private.zip`: **private full backup**. It contains Wi-Fi credentials
       and the cloud identity. Store it safely and do not share it.
     - `openrobert-<date>-<time>-share.zip`: logs and version details only; safe to attach to a GitHub
       issue if you need support.
   - You must save the private backup before the install button becomes available.
4. **Install**
   - Click **Install OpenRobert** and wait. Do **not** turn off the dishwasher, unplug the adapter or
     close the browser while installation is running.
   - The installer erases and writes both controllers, then verifies the written data. If power is lost
     during this step, reconnect and start again from step 2.
   - If the stock version is not on the known list, the installer warns you. Post the share bundle in a
     GitHub issue first so the version can be checked before using a forced install.
5. **First boot check**
   - When installation finishes, turn the dishwasher off.
   - Remove **only the GPIO0–GND (yellow) wire**. Keep TX, RX, GND and the USB adapter connected.
   - In the installer, click **Start check**, then switch the dishwasher on.
   - The installer collects the boot log for 60 seconds. A **green** result means OpenRobert boots
     successfully.
   - Turn the dishwasher off, remove all remaining wires and the USB adapter, and reassemble the front
     cover. If you skip this optional check, just remove all wires and power-cycle the dishwasher.

**Restoring stock firmware later**

Use the same wiring and GPIO0–GND jumper, select **Restore backup** in the installer, and choose the
private zip from your install session. Do not unzip it. Restoring writes both controllers; keep the
dishwasher powered during the restore. If you are restoring a backup from a different ESP32, the
installer warns you because cloud/Wi-Fi identity may not match that board.

## 4. First power-on and phone onboarding

After reassembly, power the dishwasher on. OpenRobert shows the startup splash and then the main cycle
screen. If the dishwasher has never had Wi-Fi credentials, it starts a temporary **open setup access
point** automatically.

### 4.1 Open Phone setup on the dishwasher

On the dishwasher screen:

1. Go to **Settings**.
2. Select **Phone setup** (between **Network** and **Password**) and press **Open**.

![Settings → Phone setup on the dishwasher](docs/guide/device-phone-setup-item.png)

Opening Phone setup while the dishwasher is not connected to Wi-Fi starts the setup access point if it
is not already running and keeps it alive while the QR code is shown.

### 4.2 Scan the join QR code

The screen now shows a QR code for the open setup access point:

![Join Wi-Fi QR code on the dishwasher screen](docs/guide/device-phone-setup-qr.png)

1. Open the camera on your phone and point it at the QR code.
2. The phone offers to join the open Wi-Fi network `openrinse-xxxxxx` (the last six characters are
   specific to your unit; for example `openrinse-804b50`). The network has **no password** during setup.
   Accept the join prompt.
3. Stay connected to that network. The phone's captive-portal assistant should open the OpenRobert
   setup page automatically. If it does not, open a browser on the phone and go to
   **http://192.168.4.1/setup**.

The dishwasher answers all captive-portal DNS requests and redirects HTTP probes (and `/`) to this
setup page.

### 4.3 Enter your home Wi-Fi

The phone shows the Wi-Fi setup page:

![Phone captive portal: Wi-Fi setup](docs/guide/phone-captive-setup.png)

1. Tap **Scan** and pick your home network from the **Networks** list, or type the network name into
   **SSID**.
2. Enter the **Wi-Fi password** (8–63 characters; leave empty only for an open network).
3. Optionally set a **Web password** (8–63 characters) to protect the web UI, API and Home Assistant
   later. You can also set or remove it later under **Password** in the web UI.
4. Tap **Save**. The dishwasher stores the credentials, joins your 2.4 GHz home Wi-Fi and closes the
   open setup access point. Reconnect your phone to your normal home Wi-Fi.

If your home network is not found, check that it broadcasts on 2.4 GHz and is in range. The setup
access point uses `openrinse-xxxxxx` with the unit's own suffix; the suffix is also shown in
**Settings → Network**.

### 4.4 Open the web UI from the second QR code

Once the dishwasher is connected to home Wi-Fi, go back to **Settings → Phone setup** on the
dishwasher. The screen now shows a different QR code containing the web UI address:

![Web UI QR code on the dishwasher screen](docs/guide/device-web-ui-qr.png)

Scan it with your phone camera to open the OpenRobert web UI directly in the phone browser. The QR
code uses the dishwasher's **LAN IP address** (for example `http://192.168.1.50/`); it does not rely on
mDNS/`.local` name resolution, so it works on networks that block or do not support mDNS. The address is
also shown as text on the screen and under **Settings → Network** on the dishwasher. Bookmark the page
for easy access. Because the IP is assigned by your router's DHCP server, reserve a fixed lease for the
dishwasher in your router if you want the QR code and bookmark to keep pointing to the same address
after a reboot or lease renewal (on networks that support mDNS, `http://openrinse-xxxxxx.local/` remains
available as a fallback).

The same web UI is available from any computer or phone on the same home Wi-Fi network.

### 4.5 Set up the web UI

The web UI opens on the **Status** tab. The main tabs are:

- **Status**: state, active cycle, phase, remaining/finish time, temperatures, door, tank, cassette,
  fault, link and Wi-Fi details.
- **Control**: start a cycle, pause/resume/cancel, release the door, fill the tank (with fixed supply),
  or schedule a delayed or cheapest-by start.
- **History**: completed runs, total water/energy/cost, maintenance counter and health trends.
- **Settings**: all machine, dosing, display, consumption, maintenance, tariff, network and update
  settings.
- **Cassette**, **Log**, **Update**, **Password** and **Debug**: cassette tools, event log, firmware
  updates, web password and diagnostics.

For a typical first configuration:

1. Open **Settings** and check the machine language under **Display and sound**.
2. Under **Machine**, confirm **Fill** matches your installation:
   - **Manual**: pour water into the tank by hand.
   - **Fixed supply**: the inlet valve fills the tank; a **Fill tank** action becomes available in the
     main menu.
3. Under **Consumption**, enable water/energy/cost estimates and enter your prices in **€/kWh** and
   **€/dose** (up to four decimals, e.g. `0.3529`).
4. If you have a two-tariff electricity contract, set **Tariff scheduling** to **Two-tariff**, enter the
   **Peak** and **Off-peak** prices, and mark your off-peak hours in the weekly grid. Drag across hour
   cells to paint a range, click a day name to toggle a whole day, or use the quick buttons, including
   the Dutch 23–07 + weekend preset. Cycle estimates use the off-peak price during marked hours and
   completed cycles are costed using their actual start time.
5. Under **Maintenance**, set the filter/heating-pad cleaning interval (default 20 cycles). The device
   warns when cleaning is due and the counter can be reset from Settings → Maintenance or History.
6. Tap **Save** at the bottom of Settings.

![OpenRobert web UI Settings, showing decimal prices and the tariff hour editor](docs/guide/web-ui-settings.png)

The **History** tab fills as cycles complete. Up to six custom cycle presets can be saved under
**Control** and appear on the dishwasher menu before **Custom**.

**Home Assistant (optional).** Under Settings → Network/MQTT, enter your MQTT broker address (for
example `mqtt://192.168.1.10:1883`), optional username/password and topic prefix. The dishwasher
publishes status, commands and statistics with Home Assistant MQTT auto-discovery, so the device and
common entities appear automatically on the Home Assistant MQTT integration. No cloud account is
needed. The built-in updater only contacts the configured release source when you check for updates.

## 5. First wash

1. Check **Settings → Fill** and the water tank. With **Fixed supply**, choose **Fill tank** from the
   main menu if the tank is not full.
2. Fit the detergent cassette and check/rewind its counter from the **Cassette** menu if needed, or use
   the **Ignore cassette** setting when using detergent blocks with an empty cassette fitted.
3. Select a cycle on the dishwasher screen (or in the web UI/Home Assistant) and press **Start**. The
   cycle screen shows duration, temperature and estimated water/energy/cost. You can also use
   **Delayed start** / **Cheapest by** from the main menu or web UI.
4. When the cycle finishes, open the History tab in the web UI to see the recorded run, totals and cost.

## 6. Updating firmware later

Open the **Update** tab in the web UI:

- **Check** checks the configured release source for a newer release.
- **Install** downloads and installs an available OTA update after physical confirmation on the
  dishwasher.
- **Upload** lets you upload a local `openrobert_esp32.bin` image. Confirm the update on the front panel
  when prompted. Do not power off the dishwasher while the update is written or while the power-board
  firmware is being updated.
- After an update, hard-refresh the web UI page (Ctrl+F5) so the browser does not keep an old cached
  page. Check the Update tab shows the new version/build ID.

## 7. Troubleshooting

**Installer cannot connect / no serial port**

- Check the browser: use Chrome, Edge, Brave or Opera on a desktop computer, not a phone.
- Check adapter drivers (Windows: Zadig) and that TX/RX are crossed: board TXD0 → adapter RXD, board
  RXD0 → adapter TXD, GND → GND.
- Make sure the **GPIO0–GND jumper** is fitted and the dishwasher is powered. The screen should stay
  blank while the jumper is fitted.
- Verify the adapter is 3.3 V logic. Do not connect 5 V or adapter VCC to the debug header.
- Try the lower 115200 baud rate and reseat the wires.

**Installer says unsupported version**

- Compare the detected versions with the supported list in this guide/README. Early V1.1 boards and
  ESP32 6.x do not have a working STM32 update path. For an unlisted stock version, save the share zip
  and open a GitHub issue instead of forcing an install. If you have a valid backup you may force-install
  at your own risk.

**Dishwasher shows a blank screen after removing the jumper**

- Confirm the yellow GPIO0–GND jumper is fully removed and power-cycle the dishwasher. If the screen
  still stays blank, reconnect the UART wiring and use the installer's **First boot** check (or restore
  your private backup) to see the boot log. Do not run a cycle if the control link is not working.

**Phone does not see the QR Wi-Fi network**

- Open **Settings → Phone setup** on the dishwasher; opening it starts the setup access point if
  needed and keeps it alive while the QR is on screen.
- The network is `openrinse-xxxxxx`, open/no password, 2.4 GHz. Turn Wi-Fi on your phone off and on
  again and rescan the QR code.
- If the phone joins but no setup page appears, open a browser and enter **http://192.168.4.1/setup**
  manually. On some phones disable mobile data temporarily so the phone keeps using the dishwasher's
  network.

**Setup page cannot find my home Wi-Fi**

- The dishwasher only supports 2.4 GHz Wi-Fi. Make sure your router's 2.4 GHz SSID is enabled and in
  range; a 5 GHz-only SSID will not appear.
- Check the Wi-Fi password length (8–63 characters) and special characters. If the network is hidden,
  type the SSID manually under **SSID** and scan again.

**Web UI QR does not open**

- The web UI QR code uses the dishwasher's numeric LAN IP address, so no DNS or mDNS is needed. Confirm
  the dishwasher shows **Connected** under **Settings → Network** and your phone is on the same home
  Wi-Fi (not the setup access point).
- If the dishwasher's DHCP address changed after a router lease renewal, reopen **Settings → Phone
  setup** on the dishwasher to show a QR code with the new IP, or reserve a fixed DHCP lease for the
  dishwasher in your router. On networks that do support mDNS, `http://openrinse-xxxxxx.local/` can
  also be typed manually as a fallback.
- Some guest Wi-Fi networks enable client isolation, which blocks phones from reaching other devices;
  use the main home SSID or disable AP/client isolation for the dishwasher's network.
- If you set a web password, the browser asks for username/password. The username can be left empty;
  enter the web password.

**Forgot web password**

- Use **Password** on the web UI if you are still logged in to set a new one or remove it. If locked
  out, resetting requires the device's physical controls/backup; see Settings → Password on the device
  and the restore procedure.

**Need to restore the stock firmware**

- Reconnect the UART adapter and GPIO0–GND jumper as in section 2, use the installer in **Restore
  backup** mode and select your private zip. Do not unzip it. The restore rewrites both controllers;
  keep power connected throughout.

## 8. Safety and care notes

- OpenRobert runs all output logic and safety supervision on the STM32 power board; the ESP32 display
  board handles the UI, scheduling, network and history. Keep the firmware updated and do not disable
  watchdog/safety behaviour.
- Do not open the dishwasher or touch the controller board while it is plugged in, except for the
  documented low-voltage UART connection with the dishwasher powered as described above.
- Use the **Debug** page only for diagnostics if you understand the outputs it can toggle.
- The device is local-first: it does not require a cloud service. Only the optional update check and
  optional Home Assistant/MQTT connection use your network.

If anything in this guide differs from what you see in the installer or on your unit, trust the
installer's detected versions and the [README](README.md) status table, and report the mismatch with the
share bundle so the documentation and compatibility list can be updated.
