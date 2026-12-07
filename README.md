# TAK XP – a TAK client for Windows XP

<p align="center"><img src="docs/logo.png" width="260" alt="TAK XP shield"></p>

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_me_a_coffee-support-FFDD00?logo=buymeacoffee&logoColor=black)](https://www.buymeacoffee.com/sect0101)

**A TAK client for Windows XP.** One 710 KB program, no installer, no .NET, no runtimes. It was made for a CF-18 class touchscreen tablet and talks to ATAK, WinTAK and TAK Server over mesh, TLS, packet radio and Meshtastic. TAK XP is TAK98's sister program, with the XP look, tablet mode and features made for XP.

> Current version: 1.0.0. Formerly called WinXP TAK.

Sister project of [TAK98](https://github.com/SECT0101/TAK98) for Windows 98. Also see [DOS TAK](https://github.com/SECT0101/DOSTAK) for MS-DOS.

## Features

- **Tablet mode:** large touch buttons, up to six quick-reply buttons that send with one tap, an on-screen keyboard button (Tablet PC Input Panel or osk.exe), and a top-to-bottom layout when the screen is turned to portrait
- **Connections:** mesh (multicast SA, chat and direct messages, no server needed), TAK Server over **TLS 1.2 with client certificates** or plain TCP, **packet radio** through a KISS TNC, and a **Meshtastic radio on USB**
- **Meshtastic:** positions and chat in the same TAK format as the ATAK Meshtastic plugin, so ATAK users on the mesh show up with team and role. Plain Meshtastic nodes show on the map and their text messages show in chat
- **Gateway:** relays between the mesh, the server, the radio and Meshtastic, so phones on a vehicle's Wi-Fi reach the TAK Server through one laptop
- **Maps:** USGS Topo, Imagery and Shaded Relief with a Hydrography overlay and smooth (anti-aliased) lines. Tiles are downloaded over HTTPS, kept on disk, and whole areas can be cached for offline use
- **Routing:** road directions online (OSRM) or offline from OpenStreetMap road data, off-road straight legs, TAK routes sent and received, turn-by-turn instructions, rerouting, and map tiles saved along the route
- **Data Sync missions:** follow a TAK Server mission and its map items and files come down automatically. The client syncs again whenever the mission changes
- **Photos and video:** pictures in data packages and missions are saved and tied to their markers. Video feeds on markers open in VLC
- **TAK features:**
  - GeoChat (all rooms and direct), markers with iconsets, MIL-STD-2525-style frames
  - drawings (lines, areas, boxes, circles) sent and received, geofence alerts
  - 911 / In Contact / Ring The Bell alerts
  - range & bearing, range rings, breadcrumb trails, track-up, night mode
  - MGRS readout and "go to grid"
- **Channels and certificates:** turn your TAK Server channels on and off, enroll with a username and password (port 8446), and get a warning before your certificate expires
- **Lists and alerts:** contacts and map items on separate tabs with columns you can move, show and hide; map names all, auto (no overlaps) or off; a dark theme; per-alert settings with your own WAV sounds
- **Data packages:** browse and download from the server, accept packages sent to you, and send your own. KML/KMZ/CoT import
- **Field-ready:** sets the PC clock from GPS, reads the PC model for its TAK device name, keeps a diagnostic log with crash reports, and has an optional full CoT log

## Requirements

| | |
|---|---|
| OS | Windows XP (SP2 or SP3), also Windows 2000 |
| CPU / RAM | Pentium M or better, 256 MB+ |
| GPS (optional) | NMEA 0183 on a serial port (4800/9600 baud) |
| Radio (optional) | KISS TNC on a serial port, and/or a Meshtastic radio on USB |
| Video (optional) | VLC 3.0 |

## Quick start

1. Download `TAKXP.EXE` from the latest release and copy it to a folder such as `C:\TAKXP`.
2. Set the PC's date, time **and time zone**, or turn on *Set the PC clock from the GPS*.
3. Run it, open **File > Settings**, and set your callsign, team and role, then:
   - **Mesh:** tick *Mesh SA and chat*. Devices on the same LAN/Wi-Fi appear automatically.
   - **TAK Server:** tick *TAK Server*, enter host `tak.example.com`, port `8089`, tick *Use TLS*, and pick your PEM files under *Certificates*.
   - **Meshtastic:** plug in the radio, then **File > Meshtastic radio** and pick its COM port.
4. For tablet use, turn on **View > Tablet mode**.

### Converting TAK certificates

TAK XP reads PEM files. Make them from your `.p12` files on any modern PC:

```
openssl pkcs12 -in truststore-root.p12 -nokeys -out ca.pem
openssl pkcs12 -in user.p12 -clcerts -nokeys -out client.pem
openssl pkcs12 -in user.p12 -nocerts -nodes -out client.key
```

The key is stored without a password. Give the tablet its own certificate that you can revoke, in a limited group.

## Repository layout

```
TAKXP.EXE              # the program (same file as on the release)
src/                   # C source, Makefile and resources
├── main.c, map.c      # window, settings, tablet layout, contacts, chat; the map view
├── aa.c               # smooth map lines through GDI+
├── meshtastic.c       # Meshtastic radio on USB
├── missions.c         # Data Sync missions
├── xpfeat.c           # photos, video feeds, on-screen keyboard, quick replies
├── net98.c, conn.c    # mesh, TAK Server stream, TLS (BearSSL), HTTP
├── route*.c, roaddl.c # online/offline routing and road-data download
├── ta.c               # built-in root certificates (Mozilla CA list)
├── art/               # icon and logo bitmaps
└── build_bearssl.sh   # builds the BearSSL library TAK XP links with
docs/
├── README.TXT         # the full user guide (also in the release zip)
├── licenses/          # BearSSL, stb_image and Mozilla CA license texts
├── logo.png           # the TAK XP logo
└── social-preview.png # link preview image
.github/
└── FUNDING.yml        # Buy Me a Coffee (Sponsor button)
```

## Building

TAK XP is cross-compiled with MinGW-w64 (i686):

```
cd src
python3 patch_bearssl_eku.py /path/to/BearSSL   # accept a critical EKU (needs mono)
sh build_bearssl.sh /path/to/BearSSL     # libbearssl98.a: no SSE/AES-NI/RDRAND
make BEARSSL=/path/to/BearSSL            # TAKXP.EXE
```

The EXE links only to Windows system DLLs, loads GDI+ only if it is there, skips the C runtime start-up code, and uses no instructions newer than the Pentium Pro.

## Documentation

`docs/README.TXT` is the full user guide, the same file that ships next to the EXE. Third-party license texts are in `docs/licenses/`.

## Credits

- [BearSSL](https://bearssl.org/) by Thomas Pornin, MIT license
- [stb_image](https://github.com/nothings/stb) by Sean Barrett, public domain / MIT
- Root certificates: the [Mozilla CA list](https://wiki.mozilla.org/CA), MPL 2.0 (`docs/licenses/MOZILLA-CA.TXT`)
- Map data: U.S. Geological Survey, The National Map (public domain)
- Road data: © OpenStreetMap contributors, ODbL. Online directions: OSRM

## Legal

Use these programs only on networks and radio frequencies you own or are authorized to use, and follow your local radio rules (amateur operation: your callsign on every transmission, nothing encrypted). You are responsible for complying with all applicable laws and policies. This project is not affiliated with or endorsed by the TAK Product Center or Meshtastic LLC. Meshtastic® is a registered trademark of Meshtastic LLC.

## License

[MIT](LICENSE) © 2026 SECT0101.
