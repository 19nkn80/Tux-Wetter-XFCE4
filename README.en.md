# TuX-Wetter 0.7.1 for Xfce 4

Native Xfce panel-plugin port of TuX-Wetter, a fork of the
"Tux-Wetter-1-5" KDE Plasma widget by Mastertac. *About* (panel menu or
preferences) shows the version, which also appears at the bottom left of the
weather popup alongside the credit to Mastertac. It uses Open-Meteo without an
account or API key; there are no paid or key-based provider options.
The presentation follows the ideas in the
[TuX-Wetter forum thread](https://forum.linuxguides.de/index.php?thread/17421-tux-wetter-v1-3-neue-version-25-10-26/).

## Build and install

Dependencies: Xfce Panel 4, GTK 3, libsoup 3, JSON-GLib, a C compiler and
`pkg-config`. Distribution-specific commands are in [README.md](README.md).
`notify-send` is optional and is needed only for desktop warning notifications.

```sh
make
sudo make install
```

Then add **TuX-Wetter** through *Panel → Add New Items*. `make install
PREFIX="$HOME/.local" LIBDIR="$HOME/.local/lib"` installs under `~/.local`
without administrator privileges. Restart the panel or log out and back in if
it is already running.
For a user-local install and safe panel restart, run `./install-user.sh`.
It installs only the plugin binary and desktop entry; it never replaces
personal settings. If no panel process is running, it avoids the failed
`xfce4-panel -r` D-Bus restart and asks you to restart the XFCE session.

The widget provides the panel readout, Open-Meteo forecast and geocoding,
saved places, a six-hour strip, a configurable five- to ten-day forecast, clickable daily details
with time, weather icon and temperature at three-hour intervals,
Celsius/Fahrenheit, refresh interval, color themes, and settings to
show or hide panel elements and details. MET Norway and DWD/Bright Sky can be
selected for current conditions; the forecast, UV and sunrise/sunset remain
from Open-Meteo. Air-quality index and six pollen types come from Open-Meteo;
moon phase and rise/set come from MET Norway. Public weather warnings are
queried for Switzerland (MeteoAlarm), Austria (GeoSphere) and Germany (DWD).
Desktop warning notifications have an adjustable minimum severity. DWD station
observations are shown when selecting DWD and a nearby reading is recent enough.
In version 0.4, the daily detail strip replaces the temperature graph.

Automatic IP-based location is optional and disabled by default; enabling it
sends the public IP-derived location request to GeoJS. Preferences offer
automatic, German and English display language choices, and an optional gentle
weather-icon animation while the popup is open. Settings can be exported to or
imported from an INI backup. Data is stored separately from the plugin in
`~/.config/tux-wetter-xfce/settings.ini`. Settings are written as they change,
with the previous file kept as `settings.ini.bak`; a damaged primary file is
restored from that backup on startup. Updating or reinstalling the plugin does
not overwrite either settings file.

The arrows beside the place name cycle through saved places and the gear opens
the preferences. Clicking Mastertac in the version credit opens the original
widget's releases in the browser. The right-click menu lets you copy selected
weather values, check for updates, or open the GitHub project.
The plugin checks the latest published
GitHub release at every startup for a higher version number
(no login, can be disabled in preferences) and offers an
Update/Cancel dialog; Update runs `update-user.sh` in a terminal, which
downloads the release ZIP, builds and installs the new version and reloads
the panel. The update script requires `curl`, `unzip` and `make`.
Republishing the same version is not detected as an update; it can still be
installed manually with `./update-user.sh`.

## Version history

### 0.7.1
- Added right-click actions to copy selected weather values with symbols,
  check GitHub for updates, and open the project.
- Placed the location name between the location-switching arrows.

### 0.6
- Made the forecast length configurable from five to ten days.
- Updated the layout with temperature range bars and day/night icons.
- Added update checks at startup and installation from the latest release ZIP;
  updates require `unzip`.

### 0.5
- Linked Mastertac in the version credit to the original KDE releases.
- Changed update checks and manual updates to use the latest published
  GitHub release.

### 0.4
- Added the version and KDE original credit to the weather popup.
- Made the popup more compact and aligned the daily and hourly forecasts.
- Replaced the daily graph with times, weather icons, and temperatures.

### 0.3
- Fixed persistence and display of the selected weather provider, including
  migration of older saved provider names where possible.

### 0.2
- Added location-switching arrows, a settings button, a GitHub update check,
  and an update script.
- Added an About dialog with the version and credit to Mastertac.

### 0.1
- First native XFCE panel version with weather, saved locations, hourly and
  daily forecasts, warnings, settings, and user-local installation.
- Free weather services without API keys and settings backup support.

This is a native GTK/Xfce UI, not a way to load the Plasma `.plasmoid` in Xfce.
Some Plasma behavior is still not ported: MET Norway and DWD do not yet provide
their own forecast timelines; measured readings from MeteoSchweiz and
GeoSphere are not included; warnings are not yet filtered by individual hazard
types; the English translation does not cover every settings label; and the
animated SVG weather scenes and 15-minute rain nowcast are not implemented.
No paid or API-key-based provider is offered.

This software is licensed under GPL-3.0-or-later; see [COPYING](COPYING).
