# M5Stack Cardputer Offgrid Tiny Map

> The whole planet offline, steered by vim keys.

![Cover](images/cover.png)

All of OpenStreetMap, on a microSD card, in a computer that fits in your palm.
No phone, no signal, no server: the Cardputer reads vector tiles from the card and
draws the map itself, anywhere on Earth, with the radio switched off.

## From the whole world to one airport

| ![The world at zoom 0](images/zoom-world.en.png)<br>**World**, zoom 0 | ![Japan at zoom 4](images/zoom-japan.en.png)<br>**Japan**, zoom 4 |
|:---:|:---:|
| ![Tokyo at zoom 8](images/zoom-tokyo.en.png)<br>**Tokyo**, zoom 8 | ![Haneda Airport at zoom 12](images/zoom-airport.en.png)<br>**Airport**, zoom 12 |

Real frames from the device, enlarged three times. The red dot is the position,
simulated here at Haneda Airport with `:gps fake haneda`, which is why the top bar
says `sim`. With a GPS receiver attached it says `gps`, and the dot is where you are.

The same places with `:lang ja`:

| ![The world in Japanese](images/zoom-world.ja.png) | ![Japan in Japanese](images/zoom-japan.ja.png) |
|:---:|:---:|
| ![Tokyo in Japanese](images/zoom-tokyo.ja.png) | ![Haneda Airport in Japanese](images/zoom-airport.ja.png) |

And in other colours, with `:style dark` and `:style red`:

| ![Osaka, default style](images/style-default.en.png)<br>`:style default` | ![Osaka, dark style](images/style-dark.en.png)<br>`:style dark` | ![Osaka, red style](images/style-red.en.png)<br>`:style red`, easy on eyes used to the dark |
|:---:|:---:|:---:|

## Why it is fun

* **The planet is in there.** One 78 GiB `planet.pmtiles` on a 128 GB card, zoom 0
  through 14, enlarged up to 18.
* **It runs in almost nothing.** The ESP32-S3 here has no PSRAM, and about 30 KB of
  heap is free while the map runs. Every stage streams, and no map tile is ever held
  whole in RAM.
* **It is a real keyboard, so it is vim.** `hjkl` to pan, `zo` and `zc` to zoom, `gg`
  to go to where you are, `/` to search, `:` for commands.
* **It finds places by name, offline.** `/` looks through 6.5 million of them in about a
  third of a second, [by the importance they have in Wikipedia](#searching-for-places).
* **It knows where it is.** GPS outdoors, which also sets the clock. Indoors,
  `:wigle` estimates the position from nearby Wi-Fi access points.
* **It speaks your language.** Place names are in English by default. `:lang ja`,
  `:lang de` or `:lang fr` switches them, offline, wherever OpenStreetMap has the name.
* **It takes MapLibre styles.** A PC boils a style down to a table of a few kilobytes,
  and `:style` switches between [those on the card](#map-styles).
* **It gets faster as you use it.** Each tile is drawn once and kept on the card.
* **It goes online if you want it to.** Raster tiles over Wi-Fi from a list of
  servers you can edit, also kept on the card.
* **It is tested without the hardware.** The whole firmware boots on a PC against
  stand-ins for the screen, the keyboard, the card and the network.

For the story of how it was built, and the bugs that only appeared at planet scale,
see [HACKSTER.md](HACKSTER.md).

## Quick start

### 1. Dip a toe in: the world to zoom 8

No compiler, no splitting. One firmware file, one map file, any FAT32 card with 1 GB
free. Cards up to 32 GB normally come as FAT32.

1. Download `CardputerMaps-VERSION-full.bin` from the
   [latest release](https://github.com/yuiseki/m5-cardputer-offgrid-tiny-map/releases/latest)
   and flash it at address `0x0`. This replaces the firmware on the device, along with
   its saved settings:

   ```sh
   pip install esptool
   esptool --chip esp32s3 write-flash 0x0 CardputerMaps-VERSION-full.bin
   ```

   If no serial port shows up, hold the `G0` button while plugging in the USB cable.
2. Download [map.pmtiles](https://z.yuiseki.net/static/m5-cardputer-adv/planet-z0-8/map.pmtiles)
   (681 MB) and copy it to the top of the card, under that name.
   © [OpenMapTiles](https://openmaptiles.org/), © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright).
3. Insert the card with the power off, and switch on. The whole world is there.
4. No GPS receiver? Try `:gps fake tokyo-tower`, then `gg`, then `zo` a few times.

Countries, cities and main roads are sharp down to zoom 8. Closer in, the last zoom is
enlarged, and the screen says `map data ends at zoom 8`.

To update later, flash `CardputerMaps-VERSION-update.bin` at `0x10000` instead. That
keeps your settings.

### 2. Fall in: the whole planet to zoom 14

Every street on Earth, 78 GiB, on a 128 GB card, drawn by a microcontroller. This is what
the project is for, and it takes an evening: see
[Preparing the microSD](#preparing-the-microsd).

There is a middle way too. A map of [just your own region](#only-your-own-region) goes
down to zoom 14 in a few hundred megabytes.

## Hardware

* M5Stack Cardputer ADV (M5Stamp S3A, an ESP32-S3, with **no PSRAM**).
* A 240 x 135 LCD and a built in keyboard.
* A microSD card, formatted FAT32 (see [Formatting the card](#formatting-the-card)). 128 GB holds the full planet.
* A Cap LoRa-1262 module carrying an ATGM336H GNSS receiver, for position.

The map itself needs only the Cardputer and a card. GPS needs the LoRa cap.

## Controls

The keys follow vim, because the Cardputer has a real keyboard and `wasd` does
not form a usable cross on its key matrix.

| Key | What it does |
|---|---|
| `h` `j` `k` `l` | Pan |
| `zo` / `zc`, or `=` / `-` | Zoom in / out |
| `gg` or `zz` | Go to the current position |
| `zi` | Show or hide the information bars |
| `r` | Redraw |
| `Enter` | Send a screenshot over serial |
| `esc` | Turn the screen off; any key turns it back on |
| `/` | [Search for a place](#searching-for-places) |
| `n` / `N` | Go to the next / previous match |
| `:` | Open the command line |

`z` and `g` are prefixes that wait for the next key, exactly as in vim.

| Command | What it does |
|---|---|
| `:vmap` | Switch between the offline vector map and online raster tiles |
| `:maps` | Choose the online tile source |
| `:maps-reset` | Restore the default list of tile sources |
| `:wifi` | Set up Wi-Fi on the device |
| `:wigle` | Estimate the position from Wi-Fi access points |
| `:gps fake <place>` | [Simulate a position](#simulating-a-position); `:gps real` ends it |
| `:lang <code>` | [Language of the place names](#language-and-clock): `en`, `ja`, `de`... |
| `:style <name>` | [Colours of the map](#map-styles): `default`, or a file in `/styles`. Without a name, lists them |
| `:tz <offset>` | Set the clock's offset from UTC, like `+9` or `-3:30` |
| `:log` | Start or stop a GPS track log |
| `:gpx` | Convert the last track log to GPX |
| `:ss` | Save a screenshot to the card |
| `:vtclear` | Clear the rendered tile cache |
| `:intro` | Show attribution and license |

### Searching for places

Type `/` and the beginning of a name. The matches appear as you type: whole names first, then
by importance, with what and where each one is. `;` and `.` choose, `Enter` goes there, and
`n` and `N` go on to the other matches, as in vim. `esc` goes back to the map. With `fn`,
those keys are the arrows printed on them, and pan the map.

| `/umeda` | `/springf` | `n` |
|:---:|:---:|:---:|
| ![Places that start with umeda](images/find-list.ja.png) | ![Places that start with springf](images/find-list.en.png) | ![The place, with a pin](images/find-pin.en.png) |

* Names are typed in Latin letters, whatever script they are written in: `umeda` for 梅田,
  `munchen` or `munich` for München. Spaces and accents do not matter.
* Japanese names are found by their reading, both as on signs and as the kana are written:
  `osaka` and `oosaka`, `tokyo` and `toukyou`. That includes every town area in the country,
  down to `umeda1` for 梅田一丁目.
* This works offline, from [one file on the card](#names-to-search).

The device boots at zoom 0 over latitude 0, longitude 0, showing the whole
world, and you fly in from there.

## Build and flash

The firmware uses PlatformIO with the Arduino framework.

```sh
pio run            # build
pio run -t upload  # flash
```

When several ESP32 boards are connected, device numbers like `/dev/ttyACM0` can
change on reconnect, so it is safest to pin the upload port by its stable path
under `/dev/serial/by-id/` in `platformio.ini`.

Host side tests run with an ordinary compiler, no board required:

```sh
./tools/run-tests.sh             # everything
./tools/run-tests.sh vtile geo   # only those two
SAN=1 ./tools/run-tests.sh       # with AddressSanitizer and UBSan
COVERAGE=1 ./tools/run-tests.sh  # line coverage of src/ at the end
```

The whole firmware is covered, not only the modules without Arduino code:
`test/test_firmware.cpp` builds `main.cpp` unmodified against the stand-ins in
`test/fakes/` for the screen, keyboard, SD card, Wi-Fi, HTTP and GPS, then boots
it and presses keys. The stand-ins can also fail on purpose: a full card, a card
that refuses a rename, a server that answers with garbage.

They cannot show how a real board behaves. Timing, the SPI bus, real Wi-Fi and
how the screen looks still have to be checked on the hardware.

A real tile at `test/tiles/taito-worst.pbf` adds a few more checks. It is not in
the repository, and without it the tests say so and run the synthetic cases only.

## Preparing the microSD

### Formatting the card

The card must be FAT32, because the Arduino SD library mounts FAT12/16/32 only. Cards
above 32 GB ship exFAT from the factory, so a 128 GB card almost always has to be
reformatted before it can be used here.

```sh
tools/format-sd-card.sh -n /dev/sdX          # inspect, change nothing
sudo tools/format-sd-card.sh --expect-size 127831375872 /dev/sdX
```

Run the dry run first. It prints the model, serial, size and current contents of
the device, and the size it reports is what goes into `--expect-size`; that round
trip is the confirmation. The script refuses a device the kernel does not report
as removable, refuses one holding a mounted filesystem unless given `--unmount`,
and refuses to erase anything without `--expect-size`. A device letter is not a
stable name, and `/dev/sdb` can be a card reader one hour and a backup disk the
next.

Linux only. On macOS use Disk Utility, or `diskutil eraseDisk FAT32 CARDPUTER
/dev/diskN`, then carry on below.

### Offline vector map (planet.pmtiles)

You need a planet basemap in PMTiles form, built from OpenStreetMap through the
OpenMapTiles schema, covering zoom 0 through 14. It is about 78 GiB.
[Planetiler](https://github.com/onthegomap/planetiler) builds one from OpenStreetMap
data; follow its instructions and the data's licensing. Only the small zoom 0 to 8 map
is offered for download here.

FAT32 cannot hold a single file of 4 GiB or more, so the archive is split into
2 GiB pieces named `map.pmtiles.000`, `map.pmtiles.001`, and so on. The firmware
reads the pieces as one continuous stream.

Use the helper script. It splits with `dd`, checks the PMTiles magic and free
space first, is resumable if the copy is interrupted, and verifies every chunk
against a sha256 manifest by reading the card back:

```sh
tools/split-pmtiles.sh planet.pmtiles /path/to/sd
```

The source can come from `$PMTILES` instead of the first argument, which keeps the
path out of every invocation when the same archive goes onto several cards:

```sh
export PMTILES=/srv/tiles/planet.pmtiles
tools/split-pmtiles.sh /path/to/sd
```

Add `-n` to see the plan (chunk count, free space) without writing anything.
Copying about 78 GiB over a card reader takes tens of minutes; rerun the script
to rewrite any chunk that fails verification. If you would rather do it by hand,
plain `split` also works, but without the resume and readback checks:

```sh
split -b 2147483648 -d -a 3 planet.pmtiles /path/to/sd/map.pmtiles.
```

The card layout is just the pieces at the root. There are no font files to
place: labels use a font built into the firmware.

```
/
├── map.pmtiles.000
├── map.pmtiles.001
├── ...
├── map.pmtiles.038
└── vtcache/        (created and filled by the firmware on demand)
```

The first view of a new area is slow, because the tile is inflated and rendered
before it is cached. Every later visit reads the cache and is fast.

### Only your own region

An archive smaller than 4 GiB needs no splitting: copy it to the card as `map.pmtiles`.
Planetiler can build a single country or region, and the
[pmtiles](https://github.com/protomaps/go-pmtiles) tool cuts one out of a larger archive:

```sh
pmtiles extract planet.pmtiles map.pmtiles --bbox=138.9,34.9,140.9,36.3   # around Tokyo, 252 MB
pmtiles extract planet.pmtiles map.pmtiles --maxzoom=8                    # the world, 681 MB
```

When you change the map on a card you already used, run `:vtclear` so that tiles drawn
from the old one are not shown.

### Map styles

Copy `dark.tms` and `red.tms`, from the release or from `styles/` here, to a folder `/styles`
on the card, then type `:style dark`. The choice is remembered over a restart.

Any [MapLibre style](https://maplibre.org/maplibre-style-spec/) for OpenMapTiles data can be
turned into such a file, OSM Bright or Positron for example. This needs a PC with g++:

```sh
tools/make-style.sh my-style.json mine.tms     # says what it had to leave out
```

The device could not read the JSON itself: it is often larger than all the free memory. So
the expressions are worked out on the PC for each zoom, and what is left for the device is
a few comparisons for each feature.

* Drawn: backgrounds, fills with their outlines, lines with widths and dashes, filters, and
  the colour of place names.
* Blended with the background colour instead of what is below: anything translucent.
* Left out: icons, patterns, names other than those of places, hillshades and raster layers,
  and calculations between properties.

Every style keeps its own drawn tiles on the card, so the first look at a place takes a few
seconds for each style and going back to one is instant. `:vtclear` removes them all.

### Names to search

`/` needs the file `places.idx` at the top of the card:
[download it](https://z.yuiseki.net/static/m5-cardputer-adv/places/places.idx) (254 MB), or make
it from OpenStreetMap with `tools/make-places.py`, whose first lines say how. With
`--min-score 100` it holds cities, towns and the larger stations only, for a small card.

A card reader is the quickest way to put it there. Without one, the device can fetch it over
Wi-Fi, when this is typed into its serial console. From far away that can take an hour or two:

```
dl http://z.yuiseki.net/static/m5-cardputer-adv/places/places.idx /places.idx
```

It is a tree of 2 KB blocks sorted by name, and each branch carries the highest importance
below it. So the device reads about ten blocks for a search among 6.5 million names, and
needs 7 KB of memory while it does.

### Online raster tiles (optional)

Without a `planet.pmtiles`, the firmware can also fetch standard raster tiles
over Wi-Fi and cache them to the card. The tile sources live in `maps.txt`, one
URL per line, and are selectable in the device with `:maps`. Adding a source is
a one line change to `maps.txt`; `tools/gen-map-defaults.py` regenerates
`src/map_defaults.h` at build time.

## Wi-Fi configuration

Wi-Fi is only needed for the online raster mode and for WiGLE positioning, not
for the offline map. Credentials are stored on the device in NVS and on the card
in `/wifi.txt`, and are never committed to this repository. Configure them on
the device with `:wifi`, using the keyboard.

## WiGLE positioning

`:wigle` estimates the position from nearby Wi-Fi access points using the WiGLE
API, which is useful indoors where GPS cannot fix. Like GPS, it only drops a
marker; use `zz` or `gg` to move there. Results are cached on the card so the
same access points are not queried twice. Provide your WiGLE API key with
`:wigle key <name:token>`, or place it in `/wigle.txt` on the card, which the
firmware imports once and then deletes.

## GPS and time

Position comes from the ATGM336H over NMEA. The receiver also carries the time,
so the clock is set with no network and timestamps are correct off the grid. The
raw position is smoothed before display to reduce jitter, and the marker is
drawn in a different colour when the fix cannot be trusted.

### Language and clock

Both are remembered over a restart.

* `:lang en` takes any two or three letter code that OpenStreetMap uses. Where a place has
  no name in that language, a name in Latin letters is shown. The built in font has
  Latin, Japanese and Cyrillic letters. Accents are dropped (São Paulo reads "Sao
  Paulo"), and scripts such as Hangul, Arabic or Thai cannot be drawn.
* `:tz +9` sets the clock. Until then it shows UTC, and says so. There is no automatic
  daylight saving time.

### Simulating a position

For a demo, a screenshot, or trying the map at your desk:

```
:gps fake tokyo-tower       a named place: tokyo-station, tokyo-tower, haneda
:gps fake 48.8584 2.2945    any latitude and longitude
:gps fake                   the centre of the map
:gps real                   back to the receiver
```

It only moves the marker, like a real fix; `gg` goes there. While it is on, the top
bar says `sim` instead of `gps`, and nothing is written to the track log.

## Screenshots

Press `Enter` on the device to send the current frame over serial as an image,
or use `:ss` to save it to the card.

Everything a key does can also be done over serial, one line at a time, which is
how the pictures at the top were taken without touching the device:

```
:gps fake haneda
key gg
key ====
esprec shot
```

## Data path

No stage of the render holds a whole map tile in RAM.

![Data path](images/diagram-data-path.png)

## Attribution and license

* Map data: © OpenStreetMap contributors, under the Open Database License (ODbL).
* Tile schema: OpenMapTiles. Tile archive format: PMTiles.
* Names to search: © OpenStreetMap contributors (ODbL), with names from Wikidata (CC0), the
  readings of Japanese town areas from the Address Base Registry of the Digital Agency of Japan
  (CC BY 4.0, edited), regions from Natural Earth, and the importance computed by
  [Nominatim](https://nominatim.org/) from Wikipedia. `places.idx` is under the ODbL.
* Label font: the font built into M5GFX.
* WiGLE: use of the WiGLE API and database is subject to WiGLE's terms.
* This project's firmware: Apache-2.0. See `LICENSE` and `NOTICE`.

If you build on this, keep the OpenStreetMap attribution visible, as the license
requires. The `:intro` screen shows it on the device.

## Related projects

This is part of a small series of tiny map experiments:

* M5AtomS3R Ultra Tiny Map, a 128 x 128 map controlled by tilt and clicks.
* M5Stamp Flying Tiny Map, a map carried by a StampFly drone.

This one is the first that carries its own world, offline.
