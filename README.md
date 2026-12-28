# Buzz

A configurable massage timer for the Pebble Round 2 (gabbro), written in C
using the Pebble SDK.

## Behavior

- A timer starts immediately on launch. The screen is a plain watchface: black
  background, the current time in large numerals in the centre, a small AM/PM
  below it in 12-hour mode, and a thin ring at the screen edge that fills
  clockwise as the session passes.
- The phone settings page configures the interval between milestones, the
  number of milestones, and the short and long pulse lengths. The session runs
  for interval × milestones, so the default 10-minute interval with 6 milestones
  is a 60-minute session. Interval and milestone changes apply to the next
  normal session; pulse length changes apply immediately.
- Each milestone vibrates a pattern of long and short pulses with 280 ms gaps.
  One long pulse represents five milestones, and short pulses represent the
  remainder: for example, 5 milestones is one long pulse, 7 is long-short-short,
  and 10 is two long pulses. After the final milestone the ring stays full and
  the clock keeps showing the time.
- Saving settings sends them to the watch even if unchanged. Three seconds after
  each save the watch plays a long-short-short preview; saving again before it
  plays replaces the pending preview. Preview vibrations do not reset the
  session and real timer alerts take priority over them.
- Holding Select toggles test mode and gives one tap to confirm. Test mode
  restarts the session with 1-minute milestones over a repeating 6-minute
  cycle, using a red ring. Holding Select again returns to a fresh normal
  session with the grey ring and saved interval and milestone settings.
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
src/pkjs/        PebbleKit JS phone settings page
resources/       Images bundled into the app (launcher icon)
store/           Appstore listing assets
package.json     Project metadata (UUID, platforms, resources, message keys)
wscript          Build rules
```

Full SDK docs, tutorials, and API reference: <https://developer.repebble.com>
