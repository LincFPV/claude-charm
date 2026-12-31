# Claude charm

A pocket Clawd for the Waveshare ESP32-C6-Touch-LCD-1.47. He lives in a box with real
gravity, and shows what your Claude sessions are doing over Bluetooth.

![Clawd working, asking for permission, being allowed, tilted, on his side, falling and dizzy](charm-screens.png)

An unofficial hobby project, not made or endorsed by Anthropic. It speaks the
[Hardware Buddy protocol](https://github.com/anthropics/claude-desktop-buddy) and has been tried on
Windows 11, powered over USB. Running from a battery is written but not tested yet.

## Pair it with Claude

The charm uses the Hardware Buddy link built into the Claude desktop app, so there is nothing
to install on the computer.

1. In Claude desktop: **☰ → Help → Troubleshooting → Enable Developer Mode…**, then click **Enable**
   (Enter picks *Don't Enable*). Claude restarts, and a **Developer** menu appears.
2. **Developer → Open Hardware Buddy… → Connect**, and pick `Claude-XXXX` (the name on the charm).
3. Type the 6-digit code shown on the charm.

After that it reconnects by itself. The link is encrypted, and unpaired devices are refused.

Connect from Claude, not from Windows' own Bluetooth settings. Pairing there succeeds, but nothing
uses the connection, so it drops after a few seconds and the charm stays offline.

If Claude cannot connect: remove `Claude-XXXX` in Windows Settings → Bluetooth & devices, then click
**Connect** in Claude again. `python tools/charm.py info` lists the charm's recent connection events.

## What he does

| You | Clawd |
| --- | --- |
| Tilt | leans, slides downhill, scrambles back up gentle slopes |
| Turn it on its side or over | stands on the new floor; the text flips too |
| Shake or spin | gets dizzy |
| Drop (catch it!) | panics |
| Knock on it | hops |
| Tap him / drag him | hearts / carry and throw him |
| Lay it face down | screen off |

| Claude | Clawd |
| --- | --- |
| Working | types on his laptop |
| Finished | confetti |
| Needs permission | jumps on a card: tap **Deny**, or **hold Allow** for 0.7 s |
| Not connected, left alone | sleeps |

Movement never answers a permission prompt; only a deliberate hold on the glass approves one.

## Power

- For real wireless use, connect a 3.7 V LiPo to the `VBAT` and `GND` pins (check polarity). USB-C charges it.
- On battery the screen goes off after 100 s without movement or news.
- With no Claude around it goes into deep sleep after 10 minutes, and moving it wakes it.
- **BOOT**: press for screen off/on, hold 2 s to switch off. **RST** switches it back on.

## Build

Back up what is on the board first if you may want it again (8 MB, a minute or so):

```
esptool --chip esp32c6 read_flash 0 0x800000 original-firmware.bin
```

Then, with [PlatformIO](https://platformio.org) installed and the board on USB:

```
pio run -t upload
```

To go back later: `esptool --chip esp32c6 write_flash 0 original-firmware.bin`.

`tools/charm.py` talks to the charm over USB: sensor readings, screenshots, fake tilt and touch.
It needs Python with `pyserial`.
