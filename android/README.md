# Open1602 on Android

The same engine as on the computer, as an app: SDL's activity loads it as a library
(`libmain.so`), and fingers become what the mouse does. Needs Android 9 or newer on a 64-bit device
and your own copy of *Anno 1602*.

## Installing the game's files

1. Copy the folder of an installed *Anno 1602* (the one with `haeuser.cod` and `GFX`) onto the device,
   over USB or on a memory card. [docs/install.md](../docs/install.md#gog-installer-without-windows-macos-linux)
   says how to unpack the GOG installer without Windows.
2. Start Open1602 and choose that folder. The app makes its own copy; yours can be deleted afterwards.

To replace the files later, press long on the app's icon and choose "Game files".

Everything lies in `Android/data/org.open1602.Open1602/files/` on the device, which a computer sees over
USB: `game` holds the game's files, `user` the savegames, settings, mods and `open1602.log`.
**Uninstalling the app deletes this folder**, so copy your savegames first. **Savegames** in the
settings (tab *Gameplay*) exports all of them to a ZIP file and imports such a file or a single `.o1602`,
also from a computer; an import never replaces a savegame that is there.

To make the battery last longer the game draws 30 frames a second while it is low; **Save battery** in the
settings (tab *Screen*) does so always or never.

## Controls

| Fingers | On the map | On windows and the panel |
|---|---|---|
| Tap | select; with units selected, order them there; with a building tool, place the preview | click; just beside a button counts for it |
| Double tap | all units of the same kind on screen | |
| Drag, flick | move the map, which glides on; with a building tool, draw (a road, a field) | scroll; sliders and the minimap are dragged |
| Hold (a ring shows, the phone buzzes), then let go | right click: an order, or put the preview or the tool away | |
| Hold, then drag | selection rectangle | |
| Two fingers | move and zoom the map | scroll |

With a building tool nothing is built until you tap the **green tick**: the building, road or field stays on the
map as a preview. Drag it to move it (a road, a field or a row of houses moves its end; a tap elsewhere
leads a road there and puts anything else there), turn it with the **round arrow**, drop it with the **red cross**.
Demolishing and moving buildings are confirmed the same way.

After the tick the next building of the same kind waits beside it: keep tapping for a row, drag it elsewhere, or
tap the red cross to stop building. Near the edge of the map, whatever you are dragging scrolls the map along.

The first game shows these gestures in a short introduction; **Touch ...** in the settings opens it again.

Buttons on the map stand in for keys: at the lower left pause, speed and menu; at the lower right those
of the preview, the building tools, or the selected units (attack, stop, patrol, queue orders, deselect).
A button shows its name while your finger is on it; slide off it to do nothing.

Android's back button is Escape: back, out of a tool, deselect. Controllers, keyboards and mice work as on the computer.

When the app goes into the background, the running game is kept as the last game (unless autosaving
is off), because Android may end it there.

## Building

Needs JDK 17 or newer, CMake 3.25 or newer with Ninja, and the Android SDK with platform 35, build tools 35 and
the NDK version named in [app/build.gradle](app/build.gradle). Name the SDK in `ANDROID_HOME`, or in
`local.properties` (`sdk.dir=...`); there `cmake.dir=/usr` takes the system's CMake.

```sh
cd android
./gradlew assembleDebug      # app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

The first build fetches SDL's Android package (checked against its hash) and annokit;
`-Pannokit=<clone>` uses a local annokit. `assembleRelease` signs with the key that `O1602_KEYSTORE`,
`O1602_KEYSTORE_PASSWORD`, `O1602_KEY_ALIAS` and `O1602_KEY_PASSWORD` name, else it leaves the APK unsigned.

The controls for fingers can be tried on a computer with a touchscreen too: `cmake --preset release
-DO1602_TOUCH=ON`. Without that option a desktop build has none of them.

## How it fits together

- `SetupActivity`, `GameImport`: ask for the game's folder and copy it. The engine reads plain files,
  which Android gives an app only inside its own folder.
- `GameActivity`: SDL's activity; passes `--game-dir`.
- `engine/app/menus/src/touch_gestures.*`: what the fingers mean, without a platform and with tests;
  `touch_input.*` feeds it SDL's events and pushes mouse events.
- `DisplaySettings` has other defaults here: full screen, sprites with one byte per pixel (a quarter of the
  video memory), no edge scrolling.
- The app does not update itself, and a restart (another language) happens in the same process.
