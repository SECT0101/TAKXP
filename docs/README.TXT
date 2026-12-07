TAK XP 1.0.0 - a TAK client for Windows XP
==========================================

One program, TAKXP.EXE (about 710 KB). No installer, no .NET, no
runtimes. Made for Windows XP on a CF-18 class touchscreen tablet
(also runs on Windows 2000). It is TAK98's sister program with the XP look,
large touch buttons, its own files and TAK identity (so it can sit in the
same folder as TAK98), plus tablet mode, a Meshtastic radio on USB, smooth
map lines, photos, video and Data Sync missions.

WHAT IT DOES
  - Mesh SA and chat (no server needed), TAK Server over TLS 1.2 with client
    certificates or plain TCP, server channels, and getting a certificate
    from the server with a username and password.
  - Packet radio through a KISS TNC; the compact radio format is shared
    with TAK98 and DOS TAK, so all three hear each other.
  - Gateway between the mesh, the TAK Server and the radio.
  - USGS Topo, Imagery and Shaded Relief maps with offline download, night
    mode, dark theme, track-up, rings, range & bearing, trails, drawing,
    geofences, navigation and MGRS go-to.
  - Routing: road directions online and offline, TAK routes, off-road legs,
    and map tiles saved along a route.
  - Contacts and Map items tabs with columns you can move and hide; names
    on the map all, auto (no overlaps) or off.
  - Data packages, KML/KMZ import, alerts with your own WAV sounds.
  - Device name: the PC model is read from the BIOS (e.g. CF-18); you can
    change it in Settings > Identity > Device.
  - XP additions: tablet mode (quick replies, on-screen keyboard, portrait
    screen), Meshtastic radio on USB, smooth (anti-aliased) map lines,
    photos from data packages, video feeds in VLC, Data Sync missions.

INSTALL / UPGRADE
  1. Copy TAKXP.EXE into its folder, e.g. C:\TAKXP (replace the old
     EXE; your settings in TAKXP.INI are kept). Coming from WinXP TAK: put
     TAKXP.EXE in the same folder; on its first run it copies your
     WINXPTAK.INI settings (and TAK identity) into TAKXP.INI. Then delete
     WINXPTAK.EXE.
  2. Set the clock - date, time AND time zone - or tick "Set the PC clock
     from the GPS" in Settings. Certificate checks and TAK stale times
     depend on it.
  3. Run TAKXP.EXE. Settings are under File > Settings.

  TAK XP keeps these next to the EXE:
    TAKXP.INI     settings              MARKERS.TXT  your markers
    SHAPES.TXT    your drawings         TILES\       map cache
    ICONSETS\     imported iconsets     PACKAGES\    data packages
    PACKAGES\PHOTOS\    photos           PACKAGES\MISSIONS\  mission files
    LOGS\         TAKXP.LOG diagnostics, COT*.LOG when CoT logging is on

THE SCREEN
  Left: big buttons.  Middle: map.  Right: list.  Bottom: chat.
  The list has two tabs: Contacts (TAK users: they send a contact endpoint
  or team) and Map items (markers, feeds, imports). Clicking something on
  the map switches to its tab.
  Drag the bar between map and chat (up/down) or map and list (left/right)
  to resize; the dotted grips mark them. View menu hides list or chat.
  List columns: drag a column heading left or right to move it, drag its
  edge to resize it. Right-click the headings (or View > Contact list
  columns) to show or hide Team/Type, Range, Brg, Age, Speed, Course,
  Grid (MGRS), Via and CoT type; Callsign always stays. "Reset columns"
  puts them back. The layout is saved.

  +  / -     zoom (mouse wheel and +/- keys too)
  FOLLOW     keep the map centered on you (dragging the map turns it off)
  TRK UP     map turns so your direction of travel is up (needs a GPS and
             movement over about 2 mph; a red N arrow shows north)
  NIGHT      red-on-black display
  RINGS      range rings around you
  R & B      range & bearing: tap the start, then the end point
  TRAIL      breadcrumb trails
  DRAW       draw a line, area, box or circle (see DRAWINGS)
  MARK       drop a marker at your position or the map center
  GO TO      jump to an MGRS grid or lat/lon
  911        send 911 Alert / In Contact / Ring The Bell, or cancel yours

  Map: drag to pan, tap a marker to select it. Right-click - or on the
  touchscreen hold a finger still for about a second - for: drop marker,
  navigate here, measure, center, copy coordinates; on a contact: chat,
  navigate to, range & bearing, watch video, view photo, delete your
  marker; on a drawing: geofence alerts, delete/hide.
  Top-left: callsign, MGRS, lat/lon, GPS state. Top-right (GPS): speed and
  heading. Bottom-right: scale and zoom. Status bar: cursor position.
  Names on the map: View > Map labels, or the L key to step through them:
  All names; Auto, which leaves out a name that would cover another one
  (handy when zoomed out); or Off, where only the selected contact keeps
  its name. Your own name and selected contacts come first.

NAVIGATION
  Right-click a contact or marker > Navigate to (or the contact list's
  right-click menu, or "Navigate here" anywhere on the map, or Go to with
  "Navigate to it"). A blue dashed line runs to the target and the panel at
  the bottom shows name, distance and bearing. While you are moving the big
  arrow and the text tell you which way to turn; when stopped the arrow
  points at the target on the map. "ARRIVED" shows within 30 m.
  If you navigate to a contact, the target follows them. Esc, or
  View > Stop navigation, ends it.

GO TO
  Key G or the GO TO button. Type an MGRS grid (13S DD 15508 42880, with or
  without spaces, 2 to 10 digits) or lat, lon in decimal degrees
  (39.2311, -105.9789 or N39.2311 W105.9789). Optionally drop a waypoint
  there and/or navigate to it.

DRAWINGS
  DRAW > Line, Area, Box or Circle, then tap on the map:
    Line / Area: tap each point. Finish with DRAW > Finish, Enter, a double
                 tap, or (Area) tapping the first point again.
    Box:         tap two opposite corners.
    Circle:      tap the center, then a point on the edge.
  Right-click while drawing for Finish / Undo last point / Cancel; Esc
  cancels. Then name it, pick a color, optionally shade it and turn on
  geofence alerts. It is sent to everyone in ATAK's own drawing format and
  saved in SHAPES.TXT. Other users' drawings and routes show automatically.
  Right-click a drawing to delete yours (for everyone) or hide someone
  else's.

GEOFENCES
  Turn on "Geofence alerts" for any area, box or circle (when drawing it, or
  right-click it later - other users' drawings work too). TAK XP then
  alerts - sound, chat line and red banner - when anyone, you included,
  enters or leaves it. The master switch is "Geofence alerts" in
  Settings > Options.

MAPS
  File > Map source: USGS Topo, USGS Imagery, USGS Shaded Relief, or a plain
  grid, plus "+ Hydrography" (or View > Hydrography overlay) to lay rivers
  and lakes over any of them. Source: USGS directly over HTTPS (built-in
  TLS), a proxy URL ({layer} {z} {x} {y}), or offline cache only.
  Every tile you view is saved in TILES\ for offline use. File > Download
  map area saves the current view for a range of zoom levels (hydrography
  too when it is on). USGS serves up to zoom 16; 17-18 are enlarged.

TAK SERVER
  File > Settings: tick "TAK Server", Host and Port.
  TLS (normally 8089): tick "Use TLS", then Certificates... TAK XP
  needs PEM files; make them from your TAK .p12 files on any modern PC (usual
  password atakatak; with OpenSSL 3 add -legacy if asked):
    openssl pkcs12 -in truststore-root.p12 -nokeys -out ca.pem
    openssl pkcs12 -in user.p12 -clcerts -nokeys -out client.pem
    openssl pkcs12 -in user.p12 -nocerts -nodes -out client.key
  The key has no password, so give this laptop its own certificate that you
  can revoke, in a limited group, and keep the laptop physically secure.
  If your key file has a password (it starts with BEGIN ENCRYPTED PRIVATE
  KEY), remove it on a Windows 10/11 PC with the built-in ssh-keygen:
    copy user.key CLIENT.KEY
    ssh-keygen -p -m PEM -f CLIENT.KEY -N ""
  Plain TCP: untick "Use TLS" and use the server's stcp input (e.g. 8088).

  GET A CERTIFICATE FROM THE SERVER: File > Get certificate from server.
  Enter the server, its enrollment port (8446), your username and
  password. TAK XP makes its own key (a few seconds on a CF-18), gets
  the certificate and saves CA.PEM, CLIENT.PEM and CLIENT.KEY next to the
  EXE (older copies become .BAK), then connects with them over TLS. The
  password is not saved. If no CA file is set yet, TAK XP trusts the
  server for this one sign-in and says so.

  CHANNELS: File > Server channels, or click "CH n/m" on the status bar.
  Tick the channels you want and click Apply; at least one must stay on.
  Needs channel selection on the server (x509useGroupCache="true" in
  CoreConfig.xml); if ATAK shows Channels on that server, it is on.
  TAK XP warns in chat when your client certificate expires within 30
  days.

DATA PACKAGES
  Receive: File > Server data packages lists what is on the server
  (HTTPS 8443 with your certificate; port in Server certificates). Packages
  people send you pop up "Download and import?". Every download is checked
  against its SHA-256 and kept in PACKAGES\. TAK XP shows the markers,
  KML/KMZ overlays, drawings and iconsets inside, and saves the photos
  (see PHOTOS); other files stay in the saved .zip.
  Send: File > Send data package. Pick your markers and/or drawings and/or
  any one file (up to 16 MB), then the people to send it to and/or "Put it
  on the server too". People on the server get it through the server;
  people on the mesh download it straight from TAK XP (port 8080,
  PkgPort in TAKXP.INI). Packages are not sent over the radio - too big
  for packet.

GATEWAY
  Settings > Options > Gateway. TAK XP then relays between its links:
    mesh <-> server: phones and laptops on the vehicle's Wi-Fi mesh and the
                     TAK Server see each other through TAK XP.
    radio  -> mesh and server; chat and alerts also go out on the radio.
    Meshtastic -> mesh and server; chat to all also goes out on Meshtastic.
  By default only people, their chat, alerts, markers and drawings are
  relayed - not the server's machine feeds, which would flood the Wi-Fi.
  "All traffic" relays everything. TAK XP drops duplicates so two
  gateways cannot loop.

PACKET RADIO
  File > Radio (TNC). For a KISS TNC on a second serial port (USB-serial or
  PCMCIA serial card; COM1 stays with the GPS).
    Amateur: your callsign (with -SSID) is the AX.25 source address, which
      identifies every transmission. Nothing is ever encrypted. Keep the
      content within Part 97.
    Government: any station ID; no amateur rules applied.
    Format: Compact (short text messages, works between TAK XP, TAK98
      and DOS TAK stations, and through any of them as a gateway onto TAK)
      or full CoT XML (several times longer, but any CoT-aware station can
      read it).
  Your position goes out every N seconds (default 300, 0 = never); chat,
  alerts, markers and marker deletes go out at once. Pick someone heard on
  the radio in the chat box to message them over the radio. Tick "Send KISS
  ON at start" for text-mode TNCs that need to be switched into KISS. Digi
  path (e.g. WIDE1-1) is optional. Drawings and packages are not sent over
  the radio.

MESHTASTIC RADIO (USB)
  File > Meshtastic radio. Plug the radio (Heltec, RAK, T-Beam, T-Echo...)
  into a USB port; Windows gives it a COM port (install the CP210x or CH340
  USB serial driver for XP if Device Manager shows no port). Tick the box,
  pick the port and the channel (0 = primary). TAK XP talks to the
  radio's serial API at 115200 baud - leave the radio's serial module off.
    Your position goes out every N seconds (default 300, at least 60; LoRa
      airtime is precious) and chat goes out at once, in the same TAK format
      the ATAK Meshtastic plugin uses: ATAK users on the mesh show up as
      contacts with team and role, and see you the same way. Pick one of
      them in the chat box for a direct message.
    "Show other Meshtastic nodes": plain Meshtastic radios that share their
      position show as map items.
    "Also send chat to all as plain Meshtastic text": people on the
      Meshtastic phone app see "CALLSIGN: message". Their text messages come
      in under "Meshtastic" in the chat.
  Everything goes through the radio's own channel encryption. The status bar
  shows rx/tx counts; TAK XP reconnects if the radio is unplugged.

MESH (NO SERVER)
  Tick "Mesh SA and chat". SA on 239.2.3.1:6969, chat on 224.10.10.1:17012,
  direct messages on TCP 4242. With several adapters, add
  McastIface=<your LAN IP> under [TAKXP] in TAKXP.INI.

CHAT, MARKERS, ALERTS, OVERLAYS, ICONSETS
  Chat: pick "All Chat Rooms" or a person left of the message line.
  Markers you drop (optionally with an iconset icon) go to everyone, are
  saved in MARKERS.TXT and re-sent every 5 minutes.
  Alerts: 911 button; asks before sending, repeats every 30 s until you
  cancel. Others' alerts show a flashing banner (tap to acknowledge).
  Overlays: File > Import overlay (KML, KMZ, data packages, .cot/.xml).
  Iconsets: File > Import iconset (ATAK iconset .zip).

TABLET MODE (View > Tablet mode)
  For the CF-18 as a tablet with the stylus or a finger: large buttons, the
  chat always shown, a row of quick-reply buttons above the message line
  (tap one and it is sent at once to whoever is picked in the chat box) and
  a Keyboard button that opens the Tablet PC Input Panel, or Windows'
  on-screen keyboard (osk.exe) on plain XP. View > Quick replies sets the
  buttons, one per line, up to 6 (default: Copy, Moving, En route, On scene,
  Need help, RTB). View > On-screen keyboard works in any mode.
  Turn the screen to portrait (the CF-18's rotate button or the display
  settings) and TAK XP lays itself out top to bottom: buttons in a row
  across the top, then the map, the list and the chat.

SMOOTH LINES (View > Smooth lines)
  Map lines, drawings, routes, trails, rings and symbols are drawn with
  anti-aliasing through GDI+, which comes with Windows XP. Turn it off for a
  little more speed on a slow CPU. Without GDI+ (Windows 2000 without it)
  the menu item is grayed and the map draws as before.

PHOTOS (File > Photos)
  Pictures inside data packages you import or download (and picture files
  in missions) are saved in PACKAGES\PHOTOS. When the package says which
  marker a photo belongs to (ATAK attachments), right-click that marker >
  View photo. File > Photos lists them all with a preview; Open shows it in
  Windows' picture viewer, Show on map selects its marker, Folder opens the
  folder.

VIDEO (File > Videos, or the W key)
  Markers and video aliases that carry a video stream (ATAK/WinTAK video,
  a LiveU, a drone, a camera) list their feeds here; right-click such a
  marker > Watch video, or select it and press W. Watch opens the stream in
  VLC media player (install VLC 3.0, the last version for Windows XP SP3).
  You can also type any rtsp://, rtmp://, http:// or udp:// address.

DATA SYNC MISSIONS (File > Data Sync missions)
  Lists the TAK Server's missions (API port 8443 with your certificate, like
  data packages). Follow one and TAK XP subscribes to it, puts its map
  items on the map and downloads its files (packages, KML, photos - checked
  against their SHA-256 and kept in PACKAGES\MISSIONS). When anyone changes
  the mission the server says so and TAK XP syncs it again by itself.
  Missions you follow are remembered and synced each time the server
  connects. Stop following leaves the items until they go stale. Missions
  with a password or invitation must be joined once from ATAK or WinTAK.

ROUTING (Route menu, or right-click the map)
  Road directions: right-click the map > "Road directions to here", or a
    contact > "Road directions to", or Route > "Road directions to the
    selected contact". The route is drawn in blue; the arrow and the box at
    the bottom say what comes next ("In 0.3 mi: Turn left onto Main
    Street"), how far is left and about how long. Route > Show directions
    lists every turn. Leave the route for 10 seconds while moving and
    TAK XP finds a new one. Arrival plays the "arrived" sound.
  Maps for the trip: Route > Download maps along the route saves the map
    tiles in a strip along the route (0.3 to 3 mi either side, the zoom
    levels you pick) for offline use, so the map is there when the signal
    is not. Do it before you leave, together with the road data.
  Online: TAK XP asks a routing server (OSRM). The default is the free
    public server router.project-osrm.org: no key, but it is a demo
    service for light use, so expect the odd "busy" answer.
  Offline: Route > Download road data saves OpenStreetMap roads in the
    ROADS folder:
      - All roads in the map area on the screen (zoom in to about 20 x 20
        miles or less), or
      - Main roads for a whole state or region (interstates, US and state
        highways), downloaded in 1-degree tiles. Type the name as it is on
        the map, e.g. Colorado. A whole state takes several minutes; it is
        quicker to do it on a newer PC and copy the ROADS folder.
    TAK XP joins all the files, so a route can start on your area's
    streets and continue on the state's highways. Copy ROADS between
    TAK XP, TAK98 and DOS TAK - the files are the same.
    Road data comes from public Overpass servers. TAK XP starts with
    overpass.private.coffee and, if that one is down or busy, tries
    overpass-api.de once (the main server is overloaded and bans programs
    that keep retrying, so TAK XP never loops). If both fail, wait and
    try again later, or pick a smaller area.
  Routing settings: Automatic (online, offline when there is no Internet),
    Online only or Offline only; the routing and map data servers (your own
    OSRM / Overpass servers work too).
  TAK routes: Route > New route (or DRAW > Route) - tap the waypoints, tap
    DRAW or press Enter, name it, Send. It goes out as an ATAK route (b-m-r)
    that ATAK and WinTAK show and can navigate. Routes from others: right-
    click the route > "Follow this route".
  Following a TAK route (or any line) uses straight legs between the
    points - for off-road driving or on foot. The arrow points at the next
    point; within 30 m TAK XP moves on to the next one.
  Route > Stop the route ends it.

ALERTS AND SOUNDS (File > Alerts and sounds, or the button in Settings)
  Each alert has its own on/off box and sound: new TAK user, chat message,
  emergency alert, geofence, arrived at the navigation point, data package
  received. Leave the file empty for the Windows sound, or pick a .WAV file
  (Test plays it). Also: repeat the emergency sound until acknowledged, and
  whether geofence alerts cover TAK users only or map items too. The
  Sounds box in Settings mutes everything.

OPTIONS (File > Settings)
  Sounds; dark theme; save all CoT to LOGS; how long stale contacts stay
  (gray); set the PC clock from the GPS (ignores GPS dates before 2024,
  which old receivers with the week-rollover bug report); geofence alerts;
  gateway.

DIAGNOSTICS
  LOGS\TAKXP.LOG records start/stop, settings, server connects and
  errors, GPS fix changes, clock changes, packages, alerts, radio events and
  memory every 10 minutes. It rolls over to TAKXP.OLD at 512 KB. If
  TAK XP crashes it writes the error and where it happened there and
  says so on screen - send that file in with a note of what you were doing.

TAKXP.INI KEYS (besides those in the dialogs)
  PkgPort, McastIface, McastTTL, Device, ApiPort, ApiTLS, ListWidth,
  ChatHeight, Layer, Hydro, TileMode, ProxyURL, BigButtons, Night, Follow,
  TrackUp, Rings, Trails, ShowList, ShowChat, Zoom, ViewLat, ViewLon,
  Overlay1-10, Theme, ListTab, Sound0-5, Wav0-5, AlertRepeat, FenceAll,
  RouteMode, RouteServer, MapDataServer, RouteDriving, SmoothLines, Tablet,
  QuickReplies, Meshtastic, MeshtasticCOM, MeshtasticChannel,
  MeshtasticInterval, MeshtasticNodes, MeshtasticText, Missions,
  UID (made once - keep it).

NOT IN 1.0.0
  Editing other people's drawings, the full MIL-STD-2525 icon set, drawings
  or packages over the radio or Meshtastic, missions that need a password,
  video playback inside TAK XP (VLC plays it).

BUILDING (SRC folder)
  Cross-compiled with MinGW-w64 i686. Get BearSSL's source, run
  "python3 patch_bearssl_eku.py /path/to/BearSSL" (needs mono; lets TAK XP
  accept a critical Extended Key Usage), then
  "sh build_bearssl.sh /path/to/BearSSL" and "make BEARSSL=/path/to/BearSSL".
  TAK XP links only to Windows system DLLs, loads GDI+ only if it is
  there, skips the C runtime start-up code, and uses no instructions newer
  than the Pentium Pro.

CREDITS
  BearSSL by Thomas Pornin (MIT license) - LICENSES\BEARSSL.TXT
  stb_image by Sean Barrett (public domain / MIT) - LICENSES\STB.TXT
  Root certificates from the Mozilla CA list (MPL 2.0) -
  LICENSES\MOZILLA-CA.TXT
  Maps: U.S. Geological Survey, The National Map (public domain).
  Road data and directions: (c) OpenStreetMap contributors, ODbL
  (openstreetmap.org/copyright); routes from OSRM (project-osrm.org).
