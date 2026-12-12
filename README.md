# Buzz

A 60-minute massage timer for the Pebble Round 2 (gabbro), written in C using
the Pebble SDK.

## Behavior

- A 60-minute timer starts immediately on launch. The screen is a plain
  watchface: black background, the current time in the centre, and a thin ring
  at the screen edge that fills clockwise as the hour passes.
- Every 10 minutes elapsed, the watch pulses: 1 pulse at 10 minutes, 2 at 20,
  up to 6 at 60. After the last pulse the ring stays full and the clock keeps
  showing the time.
- Back closes the app.

## Building & running

```sh
pebble build
pebble install --emulator gabbro
pebble logs
```

## Project layout

```
src/c/           C source for the watchapp
package.json     Project metadata (UUID, platforms, resources, message keys)
wscript          Build rules
```

Full SDK docs, tutorials, and API reference: <https://developer.repebble.com>
