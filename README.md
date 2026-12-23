# Buzz

A 60-minute massage timer for the Pebble Round 2 (gabbro), written in C using
the Pebble SDK.

## Behavior

- A 60-minute timer starts immediately on launch. The screen is a plain
  watchface: black background, the current time in large numerals in the
  centre, a small AM/PM below it in 12-hour mode, and a thin ring at the screen
  edge that fills clockwise as the hour passes.
- Every 10 minutes elapsed, the watch pulses: 1 pulse at 10 minutes, 2 at 20,
  up to 6 at 60. After the last pulse the ring stays full and the clock keeps
  showing the time.
- Holding Select toggles test mode and gives one tap to confirm. Test mode
  restarts the session with 1-minute pulses (1 at 1 minute, up to 6 at 6
  minutes), then repeats the cycle, with a red ring that fills over each
  6-minute cycle. Holding Select again returns to a fresh normal 60-minute
  session with the grey ring.
- Back closes the app.

## Building & running

```sh
pebble build
pebble install --emulator gabbro
pebble logs
```

## Publishing

`store/` holds the appstore listing assets: the description, the small and large
icons, and the gabbro screenshots. Screenshot names must start with `gabbro_`,
because the publish tool reads the platform from the prefix.

```sh
pebble publish --non-interactive \
  --name "Buzz Massage Timer" \
  --description "$(cat store/description.txt)" \
  --source https://github.com/skorokithakis/pebble-buzz \
  --category health \
  --icon-small store/icon-small.png \
  --icon-large store/icon-large.png \
  --screenshots store/gabbro_*.png
```

## Project layout

```
src/c/           C source for the watchapp
resources/       Images bundled into the app (launcher icon)
store/           Appstore listing assets
package.json     Project metadata (UUID, platforms, resources, message keys)
wscript          Build rules
```

Full SDK docs, tutorials, and API reference: <https://developer.repebble.com>
