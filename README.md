# ds4linux

A native Linux clone of [DS4Windows](https://ds4-windows.com/download/). ds4linux takes over your DualShock 4 or DualSense and presents it to games as a clean virtual **DualShock 4** or **Xbox 360** controller, with per-controller profiles for deadzones, button remapping, rumble strength and lightbar colour. The real controller is hidden while ds4linux runs, so Steam and games see exactly one controller, and it is handed back untouched when you stop it.

## Features

- **Virtual DualShock 4** with buttons, sticks, triggers, two-finger touchpad, gyro and accelerometer, battery level, rumble and lightbar. Or a **virtual Xbox 360** controller with rumble, for XInput-only games. Switch at any time.
- **DualShock 4, DualSense and DualSense Edge**, over USB or Bluetooth. Several controllers at once, each with its own virtual controller.
- **Profiles**, remembered per controller: stick deadzones (circular / square), trigger deadzones, gyro steering (tilt to steer), button remapping, rumble strength, lightbar colour.
- **Hotplug**: controllers can be connected and disconnected at any time.
- **On demand**: start it when you want emulation; stop it and your controllers are normal controllers again. Optionally start at boot.
- **`ds4linux-ctl`** command-line tool and a **Qt 6 GUI** with a live controller tester.
- **Generic gamepads** (Xbox, Logitech, 8BitDo, ...) can be presented as a DualShock 4 too (opt-in).

## Quick start

1. **Install** a package from [Releases](https://github.com/PalashDalsaniya/ds4linux/releases) (`.deb` / `.rpm`), or on Arch run `./scripts/install.sh`. See [Installation](docs/installation.md) for building from source and the GUI.
2. **Connect** your controller over USB or Bluetooth.
3. **Start ds4linux**, then Steam or your game. No `sudo` needed: it asks for your password once.

   ```bash
   ds4linux-ctl start
   ds4linux-ctl list        # your controller, battery and profile
   ```

   Or use the GUI's **Start ds4linux** button.
4. **Stop** it when you're done, and the raw controller works again: `ds4linux-ctl stop`.

To change settings:

```bash
ds4linux-ctl profile new Racing
ds4linux-ctl profile set Racing output x360       # emulate an Xbox 360 controller
ds4linux-ctl profile remap Racing cross circle
ds4linux-ctl -d 1 profile use Racing
```

## Building from source

To run the latest code, or a branch or fork that has no release yet, build it yourself. On Debian / Ubuntu / Linux Mint (for Arch and Fedora, see [Installation](docs/installation.md#building-from-source)):

```bash
sudo apt install cmake ninja-build build-essential libevdev-dev libudev-dev nlohmann-json3-dev qt6-base-dev

git clone https://github.com/PalashDalsaniya/ds4linux.git   # or your fork; add -b BRANCH for a branch
cd ds4linux
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DDS4LINUX_BUILD_GUI=ON
cmake --build build
```

**Try it without installing:** stop any installed ds4linux first (`ds4linux-ctl stop`), then run the daemon from the build folder with its own socket and settings:

```bash
sudo ./build/daemon/ds4linux-daemon --socket=/tmp/ds4.sock --state-dir=/tmp/ds4-state
./build/cli/ds4linux-ctl --socket /tmp/ds4.sock list    # in another terminal
./build/gui/ds4linux-gui --socket /tmp/ds4.sock
```

**Install it** (replaces an installed package's files in `/usr`):

```bash
sudo cmake --install build --prefix /usr
sudo systemctl daemon-reload
sudo cp config/99-ds4linux.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo modprobe uhid uinput
printf 'uhid\nuinput\n' | sudo tee /etc/modules-load.d/ds4linux.conf > /dev/null
```

To update later: `git pull`, `cmake --build build`, and install again.

## Documentation

| | |
| - | - |
| [Installation](docs/installation.md) | Packages, install script, building from source, what gets installed |
| [Using ds4linux](docs/usage.md) | Starting and stopping, start at boot, Steam, hotplug |
| [Profiles](docs/profiles.md) | Every setting and the profile file format |
| [Emulated controllers](docs/emulated-controllers.md) | DualShock 4 vs. Xbox 360 mode |
| [ds4linux-ctl](docs/cli.md) | Command-line reference |
| [GUI](docs/gui.md) | The `ds4linux-gui` app |
| [Generic controllers](docs/generic-controllers.md) | Non-Sony gamepads (`--generic`) |
| [Troubleshooting](docs/troubleshooting.md) | Duplicate controllers, rumble, `--debug` logging |
| [Development](docs/development.md) | Architecture, IPC protocol, building and testing |

## Game Compatibility

Tested and working:

| Game | Status |
| ---- | ------ |
| Hades | ✅ Works |
| The Stanley Parable: Ultra Deluxe | ✅ Works |
| Yakuza 0 | ✅ Works |

If a game doesn't work, try the other emulated controller (`ds4linux-ctl profile set NAME output x360`, or `ds4`). [SenseShock](https://github.com/muhammad23012009/senseshock) is an alternative for games that need a real DualSense.

If you have tested ds4linux with a game, please let me know so I can add it to this list! You can contact me on Discord: **palashd**
