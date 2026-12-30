# Log

Newest first. For each test: date, kernel or image, what changed, result.

"The owner" is the person whose phone this is, and who tests it. Older entries speak of phases: 0 is checking the phone on Android, 1 unlocking and
backup, 2 kernel, screen and touch, 3 Devuan from the card, 4 modem and texts, 5 calls, 6 daily use. Files in `private/` and `out/` are not published.

## 2026-12-30: main camera the right way up, calmer focus, videos in the browser turn the screen
Same kernel (`#37`). `pivuan-camera` 1.2, `phone-app` 0.17. From the owner's first use of the cameras and the browser.
- **Fault: photos, videos and preview of the main camera were upside down.** Both sensors sit the same way in the phone; the main one had been turned the other way, as it was only tried lying flat. Now one
  turn for both, also for where a tap focuses. The board file says so too, from the next kernel on. The owner's new photos and video from both cameras are the right way up.
- **Fault: the main camera kept focusing, worst in a video.** Every change of the view, even a small one, sent the lens through its whole range: 2.4 s of blur. Now it focuses by itself only when the picture stands
  still and has lost its fine lines, and climbs in small steps from where the lens is. While the phone moves all the time, only after three seconds without anything sharp. 30 s of video while walking around: 4 short
  corrections. The owner: "a lot better". The search for the start and for a tap leaves out the part of the range in which nothing was ever sharp (below 320; a room is sharp from 500 to 580).
- A photo waits until the focus is found, and a search that is cut off leaves the lens where it was sharp.
- **Fault: YouTube's page was wider than the screen.** It sent the page for computers. The browser now says that it is a phone (`pivuan-brave`). Chromium's own `--use-mobile-user-agent` does nothing here.
- **Fault: after a video in full screen, the browser's window was wider than the screen,** as Chromium takes its smallest size, 500 points. `phone-app` maximizes it again.
- **Full screen in the browser turns the whole screen** a quarter (`screen turned`: RandR, and the touchscreen with it), and back at the end, for a call and when the screen goes dark. After a touch, two buttons
  at the edge for 4 s: turn it, and leave full screen. Tried with a page of our own; YouTube itself is still to be tried by the owner.
- Each turn switches the panel off and on, and the kernel then says `disp_cc_mdss_pclk0_clk status stuck at 'on'`, with a call trace. 10 turns in a row went well.
- **Wall charger, first time:** recognized (DCP, 1.5 A). 8 minutes, 51 to 54 %, 0.7 to 0.9 A into the battery, 37.7 to 39.6 degrees. Ended by unplugging. Up to full: still to do.
- **The screen at full light uses more than a computer's port gives:** at 0.5 A the battery gained 175 mA with the light at 300 of 1023, and lost 69 mA at 1023, nothing else running. It then reads "Not charging".
- `tools/test-camera.sh` and all parts of `tools/test-phone-app.py` pass, with new ones for the turned screen.

## 2026-12-30: front camera: works
Kernel `#37`, started from memory. Before: `out/g51-devuan-before-front.img`. New: our own driver for the S5K3L6 (`0017`), one line in the receiver (`0018`), libcamera `+oldphone2`, `pivuan-camera` 1.1.
Mainline has no driver for this sensor. The full size, the start values and the pins are from this phone's stock settings, the values for the half size from Purism's GPL driver for the Librem 5.
- **Works:** photos of 3120 x 4192 dots, video of 1920 x 1080 at 30 frames/s with sound. A button changes between the front and the back. The preview is as in a mirror; photos and videos are as others see it.
- **It answered at the first start but sent no picture.** The sensor's own counter showed 30 frames/s, so the fault was in the receiver: the field that picks one of four was two bits wide, and the fourth became 0.
  Motorola's driver has three bits.
- **Red and blue are not swapped:** with the phone's own screen as the lamp, blue raised the blue channel against the red one by 3 %, and red lowered it by 1 %.
- **25 frames/s in a dim corner:** once the gain of the sensor was used up (16), libcamera let the exposure grow past the limit of the video mode. Fixed in our package. The main camera reaches 64 and had hidden this.
- **Focus of the main camera:** the first search after the start could begin before the lens had come from its resting place, and then miss the fine steps. Fixed.
- The light at the back cannot be switched on while the front camera is in use. The front camera has no light and no focus motor.
- Tests: `tools/test-camera.sh` now has 18 checks and passes, as do `test-call-mic.sh`, `test-rootfs.sh`, `test-card-start.sh` and `test-desktop.sh`.
- **Open:** faces and daylight; whether the picture is the right way up with the phone held upright (it follows the stock settings). White surfaces are up to 10 % too red towards one edge in this room.

## 2026-12-30: main camera, with Pivuan Camera: works
Kernel `#35`, started from memory. One block at a time: supplies (WL2864C), sensor (S5KJN1), focus motor (DW9800K, driver `dw9719`), light (AW36514). Before: `out/g51-devuan-before-camera.img`.
Pins, supplies and start values are from this phone's own device tree and stock settings. New packages: libcamera 0.8.0 with three patches, `pivuan-camera` 1.0 (`apps/pivuan-camera`).
- **Works:** preview, photos of 3072 x 4064 dots, video of 1920 x 1080 at 30 frames/s with sound, focus by itself and by a tap, the light for photos or steady. "Camera" in the menu. Saved in `~/Pictures` and `~/Videos`.
- **Sizes of the sensor:** 4080x3072 for photos and 2040x1536 for the preview show the same view; 1920x1080 for video uses nearly the whole width. The 50 megapixel size is not used.
- **The G62's receiver patch cost most of the frame rate:** it filled each buffer with a pattern, looked at every byte afterwards and wrote picture data into the log. Taken out (`0013`).
- **The lens did not answer** until the supply of its I2C lines was on (`0016`): nothing else on that bus switches it on.
- **Colours:** libcamera works on the processor and the graphics chip. Shading of the lens and colour tables were fitted to this phone's stock tuning. They will not match Android's: Motorola's processing is closed.
- **libcamera's faults found here:** black first pictures, colours that took a second, digital gain worked out but never applied, and the mode of the sensor read only once, so that exposure times and the frame rate were wrong
  after a change of size.
- **Dim light:** exposure up to 40 ms; from a gain of 8 on, four pictures are laid over each other. On a test picture: brightness noise 13.2 to 7.6, colour noise 18.1 to 3.4, no double edges.
- **Video:** the processor encodes (x264, 48 % of all cores, hottest sensor 48 degrees). Sound 20 to 40 ms behind the picture, measured with the light and a tone. The microphone needs much more gain than in a call; it gets it only while recording.
- **Calls come first:** a call or the bell ends a recording, and the microphone is let go before the call sound opens. Tried with a pretend call, not a real one. `tools/test-call-mic.sh` still passes.
- The camera, microphone and light go off when the window is hidden or closed or the screen goes dark; a small guard switches the light off even if the program dies.
- Tests: `tools/test-camera.sh` on the phone, 15 checks. `test-rootfs.sh`, `test-card-start.sh`, `test-desktop.sh` with the new card image.
- **Open:** daylight, far views, a real call while filming. A photo taken with the phone held sideways comes out turned, as the motion sensor is not used. Front, wide and macro cameras have no driver yet (the front one came later, see above).

## 2026-12-30: web browser (Brave Origin)
Same kernel. `brave-origin` 1.101.68 for arm64, installed on the phone over Wi-Fi with `curl -fsS https://dl.brave.com/install.sh | FLAVOR=origin sh` (the script was read first). It adds Brave's signed apt
repository, so updates come with the others. `rootfs/build-rootfs.sh` now does the same for new cards and checks the three keys. Checked on the phone with pretend touches.
- **Works:** web pages in their phone layout, over the whole screen; one finger scrolls, with momentum; a tap in a text box brings the keyboard, typing works. "Web Browser" in the menu; links open in it.
- **Fingers:** `pivuan-long-press` makes a finger a mouse, and with a mouse one finger would select text and two could not zoom. It now stands aside (`SIGUSR1`, `SIGUSR2`; `packages/patches/long-press`)
  while Brave is in front, and `phone-app` tells it when. The panel, the menu and the keyboard work both ways.
- Pivuan's launcher `pivuan-brave` takes the place of Brave's own (`dpkg-divert`), for the keyboard. Added there: scroll bars that take no width.
- WebGL and pages are drawn by the graphics chip (ANGLE on FD619). A 1080p H.264 video at 30 frames/s in a page: 20 of 665 frames lost, processor 24 %, hottest sensor 45.6 degrees. Its sound goes through
  PulseAudio, and Brave asks for the screen to stay on.
- Not tried yet: two fingers to zoom, a real video site, microphone and camera in web pages (programs have no microphone through PulseAudio yet).
- The owner did not hear the bell in the test below. Listened again with the phone's microphone: the bell sounds at the same strength alone, after music, and with the real button (-42 dB, 10 dB above the test tone).
  The sound tests had set the loudspeaker back to 70 % from the owner's 97 %, about 7 dB less. To be confirmed by the owner.

## 2026-12-30: sound of several programs (PulseAudio), and Pivuan Player
Same kernel. New: `pulseaudio`, `mpv`, `pivuan-player` 1.0 (`apps/pivuan-player`), `phone-app` 0.16. Checked on the phone with pretend touches, and by `tools/test-phone-app.py` and `tools/test-player.py`.
- **PulseAudio plays the sound of programs; calls and the bell do not pass through it.** The sound driver takes one player at a time. So before it rings, and during a call, the phone program sends
  PulseAudio away from the loudspeaker (`/usr/lib/old-phone/programs-sound off`), and lets it back 0.7 s afterwards. If PulseAudio does not answer within a second it is ended: a call must ring.
  - Tried on the phone: music plays, the bell takes the loudspeaker, music comes back. A video stands still at the same place meanwhile. **Not yet tried with a real call.**
  - The package `pulseaudio` brings `/etc/alsa/conf.d/99-pulse.conf`, which makes every ALSA program ask PulseAudio first, `aplay` and `amixer` too. Put aside with `dpkg-divert`. On a phone set up earlier:
    `dpkg-divert --add --rename --divert /etc/alsa/99-pulse.conf.off /etc/alsa/conf.d/99-pulse.conf`. Then, with PulseAudio frozen (`kill -STOP`), the bell takes the loudspeaker after 1 s.
  - No gaps in 11 s of a tone with all eight cores busy (heard with the phone's own microphone), and as loud as the direct way. It needs `mmap=0 tsched=0`: the driver plays only what is reported to it.
  - Stereo is mixed to mono for the one loudspeaker. After two seconds without sound the amplifier goes off.
- **Pivuan Player:** lists of music and videos, large buttons, 10 s back and on, a slider. A tap on a video fills the screen and turns it. mpv does the playing. Music goes on with the screen off.
  1080p H.264 at 30 frames/s, drawn turned over the whole screen: no frame lost, processor 16 %, hottest sensor 43.8 degrees. The processor decodes, the graphics chip draws.
- **The screen stays on during a video:** `phone-app` answers to `org.freedesktop.ScreenSaver`, which other players and browsers use too. Not when locked, and not in a call.
- Found: mpv 0.40 never shows its embedded window if ours appears at the same moment (it takes our `MapNotify` for its own). The player shows its page first.
- **TPG registered with the graphics kernel,** 8 minutes after a new search: signal 60 to 71 %, VoLTE registered. `tools/test-call-mic.sh` passes.

## 2026-12-30: graphics chip on: works
Kernel: only `&gpu` switched on (its addresses and speeds in the G62 device tree are those of this phone's bootloader), then in two more builds the heat links below. Started from memory, three times.
Firmware from this phone (`tools/make-radio-files.sh` packs it now). Before: `out/g51-devuan-before-gpu.img`.
- **Works at the first start:** "DRI3 X acceleration enabled on FD619", OpenGL 4.6, Mesa 25.0.7 from Devuan. Nothing had to be set in XLibre. Menu, files, panel and splash draw as before.

| | Processor draws | Graphics chip draws |
|---|---|---|
| Scrolling a long text over the whole screen | 52 frames/s, slowest 690 ms, processor 19 % | 58.5 frames/s, slowest 214 ms, processor 9 % |
| OpenGL in a GTK window | 22 frames/s, processor 43 % | 30 frames/s, processor 4 % |

- **Steady:** glmark2 "terrain" for 2 x 44 s at full load, 30 to 34 frames/s at 1080x2300, hottest sensor 44.8 degrees, battery 33.7. The screen switched off and on several times while it drew. No fault in the kernel's messages.
- **Heat:** the limits at 90 and 95 degrees were linked to nothing, so nothing slowed down before the emergency stop at 110. Now the graphics chip and the processor cores slow down from 90.
  Tested with pretended temperatures (`emul_temp`): 91 degrees 565 MHz, 96 degrees 430 MHz, cool again 650 MHz. The processor's two clocks step down at 91 as well.
- Top speed is 650 MHz. The stock table goes up to 880 for some chips; which kind this one is would have to be read from its fuses first.
- **Found: the chip was awake 30 % of the time with nothing moving.** JWM drew its clock three times a second, because it never stores the time drawn last. Fixed in our package
  (`packages/patches/jwm`, `2.4.6-2+oldphone2`): 3 to 4 %. With the screen off: 0 %.
- Call sound in a pretend call: `tools/test-call-mic.sh` passes.
- **Open:** a real call with this kernel. TPG was not found in the first minutes after these starts (weak signal at this spot, as before); later it was, see above.
- The owner reports that Shut Down switched the phone off within a few seconds the day before (kernel `#24`).

## 2026-12-30: menu: back from a sub-menu, and taps beside it
Reported by the owner: from a sub-menu such as Settings there was no way back, and taps on the rest of the menu did nothing. Both fixed and checked on the phone with pretend touches.
- Every sub-menu had a line "Back", which jgmenu hides by default. Now `hide_back_items = 0`.
- A tap on the main menu opened the same sub-menu again. jgmenu selects what is below the pointer only at the second movement, and a finger sends one
  (`packages/patches/jgmenu`; the package is now built here, `4.5.0-1+oldphone1`).
- **TPG came back** 15 s after a new search with Wi-Fi off, 9 minutes after the phone's second start; VoLTE registered. Before that the modem had stopped searching ("idle"), also with Wi-Fi off,
  and one new search with Wi-Fi on had found nothing. Afterwards six changes of Wi-Fi did not cost the registration. So Wi-Fi does not break it; whether it hinders the first search is open.
  Idea: search again by itself while the modem is idle.

## 2026-12-30: new kernel started on the phone: splash, battery icon and Reboot work
Kernel `#28` (`out/g51-devuan.img`), started from memory twice. Devuan was on USB 9 s after the bootloader's "Booting" each time.
- **Splash:** seen by the owner at the start, and again at a restart. No kernel text in between.
- **Reboot from the menu: works.** 4 s after the touch Linux had ended, 9 s after it the phone was in the bootloader (with the cable in). The card was clean at the next start.
- **Battery icon** in the panel, with a bolt while charging; a tap opens the readings. Changed after seeing it on the phone:
  - The icons were 110 dots apart, now 64: Wi-Fi, signal, battery, clock. The battery's program starts first, because the panel puts each new icon on the left.
  - Our charging icons did not show: GTK's own set comes before `hicolor`. They are now in `/usr/local/share/icons/Pivuan`, where Pivuan's theme finds them.
  - The tool tip stayed over the panel after a tap. GTK 3 cannot turn tool tips off, so this program gets a style of its own in which they have no size (`/etc/old-phone/no-tips`).
- `/var/log/boot.log` was missing: plymouth only keeps it with `--attach-to-session`. Now there, on the phone too.
- Charging goes on with this kernel: computer port, 100 to 380 mA into the battery, 33 degrees.
- **Open: no TPG in the first 7 minutes after the second start** ("idle", signal 0 %), also after the radio was switched off and on. A scan ended with "unknown error". The SIM is read. The same
  happened after earlier restarts at this spot; whether the new kernel plays a part is not known.
- Still to do: Shut Down with this kernel. Charging up to full and with a wall charger: at the end, when the other features are in, as the owner decided.

## 2026-12-30: ringing tone, screenshots and Wi-Fi confirmed by the owner; first part of the charging test
Kernel `#24`, `phone-app` 0.15. The owner tried the ringing tone when calling out, a screenshot and Wi-Fi: "it all works".
- **Charging, computer port (0.5 A for the whole phone): 14 minutes, 37 to 40 %,** 100 to 340 mA into the battery, at most 32.9 degrees. Ended by hand; charging is off again.
  Still to do: up to full, and a wall charger. Off after each start until then.
- Still to do: the first start of the new kernel (battery icon, splash), Reboot and Shut Down.

## 2026-12-30: battery icon and splash prepared, long charging test started
Built and tested in QEMU, **not yet started on the phone**: `out/g51-devuan.img`. The kernel until now is `out/g51-devuan-before-splash.img` (`#24`, built again from the same source).
- **Battery icon:** `cbatticon` needs `charge_full`, which our driver did not have (`kernel/patches/0005`; `tools/test-charger.sh` passes). It is the design value: the battery's age is not measured.
  Pivuan's icons have no pictures for "charging", so there are new ones: its four batteries with a lightning bolt.
- **Splash:** Pivuan's plymouth theme, larger and where the desktop's logo is. Our start system has no plymouth, so `/etc/init.d/old-phone-splash` starts it once udev runs. It keeps its
  picture until the desktop has drawn. In QEMU: black, splash, desktop, with no text and no gap. plymouth cannot be installed with `bootlogd`; it writes `/var/log/boot.log` instead.
- The kernel's text goes to `ttynull`: with `console=tty2` it still came to the screen. `DEBUG=1` images and `g51-boot.img` keep their text.
- Found in Pivuan's theme 1.0.1: a white ring in the top left corner. `Sprite()` without a picture takes the global variable `image`, which a loop leaves set. Fixed in our copy.
- **Charging test** with the running kernel (`#24`): `tools/charge-watch.sh` switches charging on, notes it every 20 s and stops at 45 degrees. From 37 %, computer port (0.5 A for the whole phone),
  screen lit: 120 to 260 mA into the battery, 31 degrees.

## 2026-12-30: ringing tone, Wi-Fi icon, screenshots, files and pictures, Reboot and Shut Down in the menu
Kernel `#24`, no restart. `phone-app` 0.15. Checked on the phone with pretend touches, keys and pictures of the screen, and by `tools/test-phone-app.py`. Not yet tried by the owner.
- **Ringing tone:** the network sends none, so the program plays one (`ringback.wav`, Australian tone and rhythm) from "Ringing..." until the answer. In a pretend call the tone was
  measured in the earpiece while the call's sound stayed open. **Not yet tried in a real call.** Open: whether announcements or a tone from the network come at the same time.
- **Wi-Fi icon** in the panel while connected, with strength; a tap opens the Wi-Fi page.
- **Screenshot:** power and volume down together, or in the menu; `pivuan-screenshot` saves it in `~/Pictures`. With the screen lit, each of the two keys now waits up to 0.2 s for the other.
- **Files and pictures:** pcmanfm (one tap opens) and Viewnior, with larger buttons (`/usr/local/bin`). No gvfs and no udisks2: they would offer the phone's internal storage. So there is no trash; deleting asks first.
- Pivuan's icons in all GTK programs. Two were missing in the menu, Reboot and Shut Down: made here (`usr/share/icons/hicolor`). No tool tips any more, a finger leaves them standing.
- **Reboot and Shut Down** are in the menu and ask first. The desktop has the right to do both (`CanPowerOff`, `CanReboot`: yes). **Neither has been used yet.**
- **Wi-Fi before mobile data,** tested with both on: traffic over `wlan0`; Wi-Fi off, over mobile data; on again, back over `wlan0`; 2 of 2 pings each time. IPv6 is off for mobile data: beside a
  Wi-Fi with IPv4 only, all IPv6 traffic would go over it. On a phone set up earlier: `nmcli connection modify mobile-data ipv4.route-metric 2000 ipv4.dns-priority 200 ipv6.method disabled`.
- **Found: when mobile data is switched off, VoLTE is gone for 8 seconds** and comes back by itself, 3 times of 3, also with the old settings. Switching on does not do it.
- Fixed: a window opened while the keyboard was up stayed short after it closed.
- `tools/test-rootfs.sh` passes (its check of the start order was older than the order), `tools/test-call-mic.sh` passes.

## 2026-12-29: missed calls and brightness confirmed by the owner
Kernel `#24`, `phone-app` 0.14. The owner tried a missed call (red number, note on the lock), calling back from the Missed list, and the darkest
brightness: "it all worked as expected". Not yet tried: a real call that rings with an own ringtone, and how long the battery lasts with the screen driver.

## 2026-12-29: phone program 0.14 with the new layout works on the phone
Kernel `#24`. The owner liked the pictures and asked for "Dark Theme" as the name of the switch.
- Installed with `tools/push-packages.sh` without a restart; TPG stayed registered. The copy of the calls and texts from before is `/root/phone-db-before-0.12` on the card.
- Checked on the phone with the pretend finger: Settings, the file list, adding a real .mp3 as ringtone and hearing it (`play` was running with it), back to the bell.
  The brightness slider set the light to 22, 1002 and 464 of 1023. Not yet tried: a real missed call, and a real call that rings with an own ringtone.
- `play` told to end keeps the loudspeaker busy for 0.6 s; killed, it is free at once. The program does the latter, so that a call can ring while a tone is being heard.
- The first version had dark knobs on dark switches on the phone; the test had forced the light theme and did not show it. Both fixed.
- `tools/test-call-mic.sh` passes on `#24`: 11 levels, -61 to -65 dB.

## 2026-12-29: phone program 0.11, new layout; tested on the computer only
`tools/test-phone-app.py`: all five parts pass with a pretend modem. **Not yet on the phone.**
- A bar at the bottom: Keypad, Calls, Texts, Contacts, Settings, with red numbers for missed calls and new texts. A new page is one line in `build()`.
- Calls: all or only the missed ones, with a button to call back; a touch on a line offers call, text and contact. A refused call is not a missed one.
  The lock and the icon in the panel count missed calls too. `phone.db` gets a column `calls.seen`; missed calls from before are no news.
- Settings: brightness, time until the screen turns off, dark or light colours, Wi-Fi, mobile data, 5G, radio, volumes, ringtones, status. A new one is one line in `settings_page()`.
- Brightness: writes `/sys/class/backlight/*/brightness` as the user. On the phone 10, 1023 and 512 were accepted when written by hand.
- Ringtones: the bell stays the default. Own .wav and .mp3 files are kept as they are in `~/.local/share/old-phone/ringtones` and played with `play` (new packages `sox`,
  `libsox-fmt-mp3`). If one cannot be played, the bell rings.

## 2026-12-29: screen driver's first start on the phone (`#24`)
Kernel `#24` (`out/g51-devuan.img`), started from memory. **Works, checked by the owner on the phone:** the picture, touch, the light fully off with the power button, and back on each time. "Smoother than before".
- The display engine, link and panel driver start; X runs on the new driver. 120 frames in 2.00 s (59.95 Hz), no underruns.
- The touch chip loads its program after the panel is up (firmware 16.0.7.0).
- The power button and slide, three times: `bl_power` 4 and 0 each time, touch off and on, 60 Hz afterwards. This is what the driver was told, not what the light did.
- Kernel warnings at 0.65 s (`PLL(0) lock failed`, `clk already disabled`): the clock code finds the clocks as the bootloader left them. The link locks afterwards.
- Reading `/sys/kernel/debug/dri/1/crtc-0/state` gives a kernel warning of its own (a missing lock in the driver). Leave that file alone.
- X draws with the processor: the graphics chip is off (`Refusing to try glamor on llvmpipe`).
- No TPG signal next to the computer in the first minutes, as after earlier restarts.

## 2026-12-29: calls work both ways after the microphone fix
Same kernel (`#23`), new `call-sound`. **Owner's test with real calls: "calls worked well".** The echo remover was off.

## 2026-12-29: screen driver prepared, not yet tried on the phone
Built, not started. `out/g51-devuan.img` has it; `out/g51-devuan-before-screen.img` is the kernel that ran until now (`#23`).
- Turned on: the display clocks, display engine, video link and its 10 nm part, all from the G62 patches, where they are reported to work.
- New: the Tianma panel in the ILI7807S driver (`kernel/patches/0010`). Every value is the stock one, compared with the device tree that this phone's bootloader hands
  over: 1080x2460, 60 Hz first, 120 Hz possible, DSC with two slices of 540x10, 755 Mbit/s for each of 4 lanes, light 8 to 1023.
- Touch follows the panel (`kernel/patches/0011`): the two are one chip, and its touch program is gone after each reset or power-off.
- The graphics chip stays off; the display driver would otherwise wait for it.
- The owner's group may switch the light (`90-old-phone-backlight.rules`), which the `screen` script already does when there is a light to switch.
- What can go wrong: a black screen. Linux and its USB shell do not need the screen, and the next start from the older image brings the picture back.

## 2026-12-29: the other person heard nothing in calls: microphone fault found, call not yet repeated
Same kernel (`#23`).
- **Owner's test with real calls:** they heard the other person on the loudspeaker and the earpiece, the other person did not hear them on either. Probably started on the loudspeaker.
- **Earpiece: cause found and fixed.** After a change from loudspeaker to earpiece the bottom microphone gave no signal at all (-150 dB; a quiet room gives -62), every time.
  `call-sound` switched the bottom microphone on before the top one was off; when the codec driver (`wcd937x_codec_enable_adc`) switches one off, it stops a clock that both use.
  The settings look the same in both cases. It came in with the change to two microphones (`0c5cfcc`). Now both go off first.
- **Loudspeaker: cause not proven.** The top microphone gave a signal in every pretend call. The only part of that path that had never been in a real call was the audio processor's echo and noise
  remover (0x10f71), and what it sends cannot be heard without a call. It is now off; the top microphone stays. To try it: `REMOVER=69489 call-sound speaker`.
- New: `tools/test-call-mic.sh` measures the microphone in pretend calls through 13 changes. The old script fails at each change to the earpiece, the new one passes all 13.
- **Battery without a cable, light of the screen always on: 48 to 26 % in at most 86 minutes**, about 0.5 A (2 W); 34 to 38 degrees in the readings looked at. The owner found the screen hot and
  went back to Android. A dark screen does not help until there is a screen driver.

## 2026-12-29: phone left running on Devuan while the computer is off
Same kernel (`#23`). Battery 48 %, not charging (the charger control is off after each start). `tools/battery-log.sh` notes the battery once a minute in
`/var/log/old-phone/battery.log`: the first look at how long it lasts with the light of the screen always on. Loudspeaker call test to come from the owner.
Next: the screen driver (leads in `docs/HARDWARE.md`). Test helpers saved: `tools/pretend-touch.py`, `tools/desktop-check.sh`.

## 2026-12-29: Wi-Fi connects; locked out by an open menu, Menu button and keyboard fixed
Same kernel (`#23`). `phone-app` 0.9, `jwm` 2.4.6-2+oldphone1 (new, our own build). The owner tried the phone with a finger, the fixes were tried with pretend touches on the phone.
- **Wi-Fi works:** the owner connected it with the Wi-Fi page. Internet over it with mobile data on beside it (3 of 3 pings through `wlan0`), and `apt` installs packages.
- **Fault: the phone could not be unlocked.** A menu was open when the screen went dark. An open menu takes all keys and touches, so the power button did not reach the lock.
  Now the lock and a call first close whatever holds the screen, and the power and volume keys are read as raw events, which come in any case. On the phone: menu open, dark,
  power, slide: unlocked.
- Also found: an open window of the phone program itself (new contact, Wi-Fi password) could have kept the slide and the call buttons from working. Fixed. After a call it is
  back with what was typed. Tested on the computer.
- **Fault: the Menu button did nothing.** The long press program sends press and release of a tap together, and JWM throws away a release that waits when it handles the press.
  The button stayed pressed and held the screen, which also blocks the lock. Fixed in JWM (`packages/patches/jwm`). The same can happen in Pivuan on a slow screen.
  A pause between press and release (40 ms) did not help: the X server was busy copying the picture and read both at once.
- **Fault: the keyboard did not come up by itself.** `gir1.2-atspi-2.0` was missing, which Onboard only recommends. Now it comes up in the phone program and in the terminal.
- New on the Status page: after what time the screen goes dark (30 seconds to 30 minutes, or never). The lock itself still goes dark after 10 s.
- After unlocking, a text box needs one tap before typing goes on.

## 2026-12-29: Wi-Fi starts and sees networks; long press works; TPG found after a start at the computer
New kernel (`#23`: the Wi-Fi parts and `INPUT_UINPUT`), from memory.
- **Wi-Fi: the chip and its firmware start** (WCN3990, WLAN.HL.3.3.2) a few seconds after the modem, and it finds networks at 2.4 and 5 GHz, up to 85 %. **No connection tried yet.**
- The chip does not get its own address and makes one up at each start. NetworkManager now uses a steady one for each network (`20-old-phone-wifi.conf`).
- `chan info: invalid frequency 0 (idx 41 out of bounds)` in the kernel log at each scan. The scans work all the same. Not looked into.
- **Long press works:** a finger held still opens the menu when it is lifted. With pretend touches given to the touchscreen's input device; also: while dark, both the
  touchscreen and the long press pointer are off and nothing opens; on the lock nothing opens; the slide unlocks.
- **TPG after about 2 minutes, at the computer,** 67 %, VoLTE registered. Earlier the same day a fresh start there found nothing. Why it differs is not known.
- The owner confirms: no mouse cursor on the dark screen.

## 2026-12-29: open windows back in the panel, no cursor on the lock, long press found out
`phone-app` 0.8, same kernel, no restart.
- Owner's tests: **the 4G/5G switch works, at once; the power button and the slide to unlock work with a finger.** The owner switched mobile data on.
- **Long press does not open the menu.** `pivuan-long-press` was installed but nothing started it (before, a plain tap opened JWM's own menu), and the kernel lacks
  `INPUT_UINPUT`, without which it cannot run. The desktop starts it now, and the new kernel has the option. **Not tried yet: needs the restart.**
- With it a finger is a mouse for all programs. `phone-app` still scrolls its lists with one finger; other programs need two fingers. Tested on the computer.
- The panel shows the open windows again; the menu no longer lists them. Seen in a picture of the phone's screen.
- No mouse cursor on the dark or locked screen; it did not need the panel driver. Tested on the computer.
- `push-overlay.sh` no longer overwrites the phone's own choice for mobile data.
- XLibre is what runs: "XLibre X Server 1.25.2.2", package 25.2.2 from Pivuan's repository.

## 2026-12-29: Wi-Fi prepared, not tried on the phone yet
- Device tree: the Wi-Fi part (WCN3990, its firmware runs on the modem) with its six supplies, at the voltages of the stock driver. The kernel compiles (`out/g51-devuan.img`).
  **It has not run: that needs a restart**, after which the phone may not find TPG at the computer.
- The calibration for this model (`bdwlan_cypfq_ipa.bin`, as `board.bin`) and `firmware-5.bin` are on the card. The Wi-Fi rules per country are built into the kernel.
- `phone-app` 0.7, with a Wi-Fi page: switch, list of networks, password. Tested on the computer with a pretend `nmcli`; on the phone it is installed and starts.
- **Fault in the test, not in the program:** `test-phone-app.py` failed now and then, because two threads used the event loop of the screen-reader library. The pretend modem
  now has a loop of its own, and several tests can run at once: 12 of 12 runs passed.
- Seen: if the phone program ended, nothing started it again, and then no call rang. Now `keep-phone` does. Tested on the phone with a forced crash (back within 6 s) and with a
  restart of the desktop (one copy, not two).

## 2026-12-29: screen lock, no touching at the ear, Pivuan's menu, mobile data, clock from the network
Kernel of `3b2a84f`, `phone-app` 0.6. No restart, the phone kept TPG (76 to 80 %).
- **Reason:** in a call, the cheek on the screen opened about ten terminals.
- **Power button:** screen black and touch off; again: lock with clock and "slide to unlock". By itself after 2 minutes, and after 10 s on the lock. In a call at the ear after 3 s;
  the power button shows the call again. The call covers the whole screen, the panel too. An incoming call lights the screen without unlocking. Tested on the phone with button
  presses made by software: touch goes off and comes back, several times. The first version did not get touch back (`xinput` lists a device that is off with a mark before its
  name). **Not tried yet: a finger on the slider, and a real call at the ear.**
- **The light of the screen stays on when it is black, so this saves little battery.** The panel takes its brightness only over its video link (DCS), so that needs a real panel driver.
- `elogind` no longer switches the phone off with the power button (seen in its settings on the phone).
- **Menu:** `jgmenu` with Pivuan's scripts, larger. A program that is added or removed shows within 3 s (tried with a pretend program). Panel: only Menu, signal and clock.
- **Mobile data works:** APN live.vodafone.com through NetworkManager, internet reached (3 of 3 pings), VoLTE stayed registered. Off by default; switch on the Status page.
- **4G/5G switch** on the Status page: tested on the computer only, as changing it could lose TPG.
- **Clock:** set from the network's time at start (`network-clock`); before, Linux ran in 1970.

## 2026-12-29: bell, volume keys and loudspeaker work in real calls; echo on the loudspeaker, fix prepared
Kernel of `3b2a84f`, `phone-app` 0.5, scripts of `4e15302`.
- **Owner's test with a real call: all of it worked**: the bell, answering, the volume keys and sliders, the loudspeaker and back to the earpiece.
- **On the loudspeaker the other person heard an echo of themselves.** Nothing removed it: the call used the bottom microphone, next to the loudspeaker, and no echo remover.
- Now, on the loudspeaker only (`call-sound`):
  - **The top microphone (AMIC3), as in Android.** With the same bell it hears 21 dB less of the loudspeaker (-46 against -25 dB; the empty headset input: -85 dB).
    With this kernel it arrives as SWR_MIC0 when used alone, not as SWR_MIC4 as in the stock settings. Both microphones at once do not work: they end up on the same channel.
  - **The audio processor's echo and noise remover** (`VoiceMMode1 TX Topology` 0x10f71). It accepts this one, and refuses 0x10f72 and an invented number. It runs without
    Motorola's tuning, which Android loads from `Speaker_cal.acdb`.
- The switch works in a pretend call. **Not tried in a real call: whether the echo is gone, and how the voice sounds, is not known.**

## 2026-12-29: FIRST CALLS under Linux, both ways; bell, volume keys, loudspeaker switch
Kernel of `3b2a84f`, from memory. The owner took the phone outside, where it found TPG (83 %) and VoLTE registered by itself.
- **Calls work: received and made, and both people heard each other, with the earpiece** (owner's report). VoLTE over TPG.
- The phone kept TPG afterwards at the computer, at 50 to 80 %, where a fresh start had found no network at all. So finding a network seems harder for it than
  keeping one. The owner's observation: the trouble began when 5G was switched on in the area; Android and Linux both show 5G here. Not tested yet.
- **Loudspeaker during a call: silent** (the other person still heard the owner). Kernel: `aw88261: start failure (-1)`, three times. Two causes: the kernel ties a call to its
  outputs when the sound is opened, so the call went on playing to the earpiece path that had just been switched off; and the amplifier was switched on before its clock ran.
  Now `call-sound` lets `q6voiced` close the sound, switches, and lets it open again (signals USR1 and USR2; `packages/patches/q6voiced`). In a pretend call it takes 0.1 s and
  the amplifier starts without errors, several times in a row. **Not tried in a real call yet.**
- **Bell:** `tools/make-ring.py` makes the ringing of an old wall telephone, in the Australian rhythm. Heard by the owner on the loudspeaker, and measured with the microphone: from
  -60 to -23 dB at volume 60, -15 dB at 90, nothing at 0; also after a stopped ring and after a pretend call. Not yet heard for a real incoming call.
- **Volume keys** (`phone-app` 0.5): they change the volume in use and show two sliders, calls and system. Earpiece and loudspeaker each keep their own. Tested on the computer with
  pretend keys; the real keys are not tried yet.
- ALSA's `dmix` does not work with this sound driver (it plays nothing), so one program at a time can play. If one is playing, the bell cannot ring.

## 2026-12-29: sound works on the G51: loudspeaker, microphone and earpiece; no call made yet
Kernel 7.3.7 with patches 0008 and 0009 and the sound parts of the device tree, from memory. Measured with `/usr/lib/old-phone/sound-test`: it
plays a quiet 660 Hz tone and measures it with the phone's own microphone. No person has listened yet.
- **Loudspeaker (amplifier AW88261, chip id 2113) and microphone: work.** Tone from about -90 dB to -51 dB while playing.
- **Earpiece (codec WCD9370, output EAR): works.** Tone from -86 dB to -57 dB while playing.
- The earpiece was silent at first because of **a fault in the Linux driver of the codec**: it copies the device tree's channel list into a table without
  checking the length. A list of 12 entries, for a table of 11, overwrote the setting of the left output next to it. Patch 0009 checks
  the length, and our list now has 11.
- Patch 0008 lets the sound of a call go to the codec. `q6voiced` (new package) opens the sound path when ModemManager reports a call. Not tried in a call.
- `phone-app` 0.4 has a loudspeaker button with an icon on the call screen; it runs `/usr/lib/old-phone/call-sound`. Tested on the computer only.
- **No network after this, at the same place.** Network scans by the modem finish normally and find nothing at all. The kernel from before the sound work, which found TPG
  earlier the same day, also finds nothing (watched 2 minutes and one scan). So this does not point to the sound work; the phone is to be tried outside.
- Desktop: no terminal at start any more, and the logo is in the top third. Seen in a picture of the phone's screen.

## 2026-12-29: on the TPG network under Linux; our own phone program
Kernel of `6f23ad3`, from memory. Modem started by hand with `DATA=yes`.
- **Registered with TPG on LTE (home network), -108 dBm, later -96 dBm.** It took about 3 minutes. Android measured -110 dBm just before in the same place, after 5 to 12
  minutes without service. So the radio works under Linux and receives about as well as Android.
- It lost TPG after some minutes and heard Optus (505-02), which refused it ("no suitable cells"): normal for a TPG SIM. That answer also shows that the radio transmits.
- **It left TPG again about 35 s after each registration, at the same signal strength.** Cause: the modem comes "voice-centric" (EPS mode csps-1). Without VoLTE it
  gives up 4G to look for 2G or 3G, which Australia has switched off. Set to "data-centric" (csps-2): stays registered (watched 1.5 minutes; before: 35 s). The setting is lost
  when the modem restarts, so `/usr/lib/old-phone/stay-on-4g` sets it after ModemManager starts. To look at again when VoLTE works.
- **VoLTE is registered with TPG under Linux** (14:09): `ims-status` says "registered; calls: yes" (IMSA status 2, voice service 2 = full, over LTE). What it took: `81voltd` running,
  then the radio off and on. The modem asked it for a connection to APN `ims` (IPv6, profile 2); ModemManager made it within 0.1 s. The first start of `81voltd` had its messages
  switched off, so its empty log said nothing. It now starts before the modem and logs (order not tested with a restart yet). No call made yet.
- `/usr/lib/old-phone/ims-status` (new) asks the modem for this; `qmicli` cannot, as the modem wants "bind" and the question from one client.
- **First text message received under Linux** (14:00, from another phone, 13 characters): saved by the phone program. ModemManager then warned "Couldn't delete 1 parts from
  this SMS". It lists the text without a storage place, so probably nothing is stored in the modem (not confirmed).
- **Texts work both ways under Linux**, tested by hand with the phone program: received 14:00, reply sent 14:03 (the network took it), another received 14:03. The user confirmed that the reply arrived.
- The writing box was hidden under the on-screen keyboard: JWM applies the keyboard's reserved space only to windows maximized afterwards. The phone program now looks where the
  keyboard is and ends its page above it (0.2, seen on the phone). 0.3: a text that ModemManager could not delete is not announced again after a restart of the program (tested on
  the computer; installed, used from the next start of the program).
- **ModemManager finds the modem** and reports "registered". No text and no call tried yet.
- **`phone/phone.cpp`, the owner's idea: one window for calls, texts, contacts and status,** with the signal in the tray. C++ and GTK 3, about 135 kB, no new libraries on the phone.
  It takes the place of GNOME Calls and Chatty. `tools/test-phone-app.py` works its buttons against a pretend modem: PASS (25 checks). On the phone it starts and shows the
  modem's state. Texts, calls and Onboard with it are not tried on the phone. There is no ringtone and no call sound yet.
- 000, 112, 911 and 106 ask first and say that emergency calls are not proven. They are not blocked.
- `tools/phone-picture.sh` saves a picture of the phone's screen.

## 2026-12-29: the modem's own startup script works; SIM ready, radio on, but no network heard yet (solved, see above: weak signal)
Kernel of `6f23ad3`, all from memory. The modem was started with `service old-phone-modem forcestart`.
- **Works:** the script writes the unit record, starts the modem and selects the SIM. SIM "ready", its lock check "ready", PIN off. The modem has an IMEI (value not
  shown or compared) and chose the carrier profile `VHA_AUS` by itself. Setting it "online" works. "shutting-down" after a start is normal (the G62 notes say so too).
- **Data path (IPA) and modem together: run,** 4.5 minutes without a crash. Without IPA the modem crashed after 4.5 minutes (`EX:kernel:0x0:enl2_dl`, one run); Linux
  restarted the modem and the phone stayed up. So the modem should only run with `DATA=yes`; the cause is likely, not proven.
- **Open: no network.** All bands allowed, automatic, "not-registered-searching", then "not-registered" after about 1.5 minutes. Two scans finish and find nothing.
- Not the cause: L12, which stock keeps always on (tried on, no change; taken out again). The refused file `mcfg_hw/mbn_hw.dig` is missing on stock too.
- This spot is weak: Android had about -107 dBm here, and once no service until the SIM was reseated.
  **Compared: Android, same place, minutes later: SIM loaded, "out of service", no signal of any kind** (5 minutes after its start). So nothing points to a fault in
  Linux so far, but reception under Linux is not proven either. Next: get service in Android first (SIM reseated, better spot), then start Linux there.
- The unit record is written before the modem's first start only. After the modem crashed and restarted by itself, the phone stayed up.
- Logs: `private/hw/modem-1/{service1,service-ipa}.txt`.

## 2026-12-29: FOUND: the modem needs Motorola's unit record; with it the modem runs and the phone no longer resets
All starts from memory. Nothing was written to internal storage.
- **Cause:** Motorola's kernel leaves a record in shared memory (SMEM item 134) "for modem": hardware revision, serial number, radio variant
  (`drivers/mmi_info/mmi_unit_info.c`). Ours did not. With this phone's own values in it, the modem starts with all its real settings and its radio driver.
- **Control, same kernel:** with the record: runs (2 of 2, watched 20 s and more). Without it: resets, as in every earlier run with all real settings.
- What the modem does wrong without the record is not known. Probably it sets up its radio for another hardware version.
- State after the start: 51 services, SIM seen in slot 1. The operating mode reads "shutting-down". No registration tried yet.
- New: `kernel/patches/0007-mmi-unit-info.patch` (`/dev/mmi_unit_info`, write once), `tools/make-unit-info.py` (fills the record from the private files; it holds
  the serial number), and the modem's init script writes it before the start. `START=no` stays.
- **Ruled out today, each with a reset:** all bus, radio, audio-bus, storage and debug clocks on together with a running ADSP; the SMMU letting unknown users through.
- The bus error before the reset was seen a second time (`281 NOCERR`, CPU 5). Its address stays unknown: the debug unit (DCC) reads as zero on this phone, also
  with its clock on; a direct read of the system bus log at the error did not return; the modem's memory is empty after the restart.
- **Do not read 0x45f1000 (the modem's mailbox to the power manager) from Linux: the phone resets at once.**
- Logs: `private/hw/modem-1/{buslog,allclk,bypass,unitinfo,unit-without,unit-with2}.txt`.

## 2026-12-29: the reset during the modem's radio start is a bus error (solved, see above)
Continues the entry below. All starts from memory. Same kernel as `6aa799d`.
- **What orders the reset: the secure firmware, because of an error on an internal bus.** Its counter `282 NOCERR` goes from 0 to 1, on CPU 6, and that is
  the last thing recorded before the phone resets (one run). Seen with `tools/watch-secure.c`, which notes the secure firmware's counters in memory that survives a reset.
- **Not a power fault.** The PM6125 records a warm reset ordered by the main chip (0x8c2 = 02, 0x8c4 = 40; after a normal restart 00 and 80), after two
  resets. The G62 notes report the same for its GPS reset.
- **The modem switches its own supplies on, through the RPM** (`tools/watch-supplies.py`, reads the power chips): PM6125 S1, S2, L3, L6, L15, L19, L20, L23 and
  PMR735A L4, L5, L6. So the plan to add the stock supply list is dropped; missing supplies are now unlikely.
- Only in the run that resets, about 20 ms before the end: L17 (level supply LPI_MX, of the audio side) goes from 888 mV, low power, to 880 mV, full power.
- A first version of the watcher read the wrong places (it took the 32-bit counts for 64-bit ones); its "nothing changed" does not count.
- "stat failed" in the logs of tqftpserv is not a missing file: it also appears when the file is then served from the next folder. "unable to open" is.
- **Do not read 0x1900000 (config bus) from Linux: the phone froze** and had to be restarted by hand. Motorola's kernel has the debug unit (DCC) read it.
- Tools, all read-only for the phone's storage: `reset-record.py` (why it last reset), `watch-secure.c`, `watch-supplies.py`, `bus-errors.py` (DCC; did not work, removed again).
- Logs: `private/hw/reset-1/`, `private/hw/modem-1/{watch1,no821-supplies,real-supplies}.txt`.

## 2026-12-29: charging works; the modem starts, then resets the phone when it switches its radio on (solved, see above)
All starts from memory (`fastboot boot`). Nothing was written to internal storage. Kernel of `afe1e8c`, later with ADSP and CDSP switched on.
- **Battery readings: work.** 30.1 degrees (Android 30.2), 4.07 V, 73 % (Android 79 % while charging). Nine readings in 40 s agree.
- **Charging: works,** watched for about 35 s from a computer port: 140 to 240 mA into the battery, limit 4.35 V, 31 degrees. Off again at every start until
  `/sys/module/pm7250b_charger/parameters/control` is 1. Not tried: a long charge, a wall charger, a full battery, the cut-offs.
- **ADSP and CDSP: start** on command (new in the device tree; firmware added by `tools/make-radio-files.sh`). The audio services appear. No sound tried.
- **Data path (IPA): its driver starts** ("setup completed successfully"). No data tried.
- **Modem: its firmware is accepted and it runs,** but with this phone's real settings the whole phone resets about 1.4 s after rmtfs starts serving them.
  Linux and the modem report no error, and the crash log just ends, so something outside Linux resets the chip. What is not known: what, and why.

| Start of the modem with | Result |
|---|---|
| no rmtfs (18 s) | runs |
| blank modem_fs1, fs2, fsg, fsc (copies in memory) | runs, 51 services |
| real fsg and fsc, blank fs1 and fs2 | runs, 51 services, SIM seen in slot 1; no IMEI; mode "factory-test"; low-power mode works too |
| all real, but without `modem_pr/so/821_0_0.mbn` | runs, 51 services, SIM seen; mode "offline" |
| all real | **resets** |

- `821_0_0.mbn` calls itself `rfc_hwid821_cyprus_row_evt`: the driver for this phone's radio board. So the reset comes when the modem sets up its radio hardware.
- All real, and one thing changed; it still resets, so these are not the cause on their own: memshare off; Wi-Fi firmware hidden; IPA started first; CPU deep
  sleep off; ADSP and CDSP started first; supplies S5, S6, S7, L12 held; the core power levels (rpmpd) held at the bootloader's level.
- A first try at holding the power levels, with a device tree node, had no effect (the log said so). The result above is from the second try, in the driver.
- Describing every stock supply in the device tree: **that kernel did not start.** S1 is one of the core levels (the G62 file warns of it). Taken out again.
- Next: 1. read why the PMIC reset (pm6125 registers 0x8c0 to 0x8cf, not yet read); 2. the same supply list without S1, first only the PMR735A ones, one group per
  start; 3. compare clocks and bus votes with Motorola's `clk-smd-rpm.c` and `interconnect/qcom/holi.c`; 4. the G62 notes report the same silent reset when GPS
  is switched on, and the radio driver has a GPS part.
- Tools: `tools/try-modem.sh` (the scripts of this session tidied into one; the tidy version has not run on the phone yet). Devuan itself can read the crash log
  (mount pstore), so the rescue system is not needed for it. Android overwrites it. The rescue system failed to show up on USB once, after the first reset.
- Fixed: NetworkManager had D-Bus start ModemManager although it was switched off. The card has all new packages, settings and modem files. `START=no` stays.
- Logs: `private/hw/modem-1/`.

## 2026-12-29: battery, charging and modem prepared together, not yet tried on the phone
The owner asked to prepare all of it before the next test. On the phone the parts are still switched on one at a time; one kernel image allows that.
- **Battery and charger:** new driver `kernel/patches/0005-pm7250b-battery-and-charger.patch`, our own. Registers from Motorola's GPL headers.
  - It **only reads** until `/sys/module/pm7250b_charger/parameters/control` is 1. At the start it logs how the bootloader left the chip.
  - In control: at most 4.35 V (stock 4.40), 2 A into the battery, 0.5 A from a computer and 1.5 A from a wall charger, always 5 V. It charges only
    from 5 to 45 degrees, stops when a reading fails, and switches the phone off below 3.3 V. The chip's watchdog stops charging if Linux hangs. At
    shutdown the chip gets its old settings back.
  - Battery: "JK50", 5000 mAh, made by ATL, from the device tree of our own phone. Percentage from its voltage curve and the measured current.
  - `tools/test-charger.sh` runs the driver with a pretend chip: limits, temperatures, faults, percentage. PASS. It cannot show that the chip obeys.
- **Modem:** switched on in the board file. Memory areas, data path addresses and interrupts are the same in our own phone's tree as on the G62.
  - It does not start by itself. `/etc/init.d/old-phone-modem forcestart` serves its files, starts it and selects the SIM. `START=no` until tested.
  - Firmware and settings are **copies from our backup, slot b**, put on the card by `tools/make-radio-files.sh` and `tools/push-radio-files.sh`. The
    internal storage stays off in our kernel, so Linux cannot reach the originals.
  - First packed from slot a by mistake, as the G62 notes do; the data path and Wi-Fi firmware differ between the slots. Corrected before use.
  - `kernel/patches/0006-ipa-firmware-first.patch`: the data path driver looks for its firmware before it touches the hardware.
- **Packages** (`packages/build.sh`): `old-phone-rmtfs`, with all code for writing and for finding partitions removed; `81voltd` 1.2.0; ModemManager
  1.24.0 with two fixes (first SIM slot with a card, crash after a network message). The third G62 fix is for code that 1.24.0 does not have.
- The new kernel passes `test-g51-boot.sh` and `test-card-start.sh`.
- Also: the phone was started into Android again after the touch tests. The owner confirms the "Keys" button and the menu on a long press.

## 2026-12-29: touch confirmed in use, five restarts in a row, keyboard for the phone
- The owner confirms: taps land in the right place, menu, typing on the on-screen keyboard and dragging windows work, sizes are good.
- **5 clean restarts of Devuan out of 5**, each with touch running, XLibre up, no kernel faults, 37 degrees C. With the starts before, 7 of 8 starts with
  the touch driver were good. The failed one (the first) did not come back and stays unexplained.
- Keyboard: Onboard was tiny, at its default for computers. Now docked along the bottom over the full width, layout "Small" (with Esc, Tab, Ctrl, arrows),
  a "Keys" button in the panel, and set to come up when a text box is tapped. Script and most settings are Pivuan's. The owner asked for the Pivuan
  logo as the background: `usr/share/old-phone/background.png`. Seen in QEMU and copied to the phone; the owner has yet to look at it.
- New: `tools/push-overlay.sh` copies changed settings to the running phone over the cable. `tools/test-desktop.sh` uses the current overlay, and
  `--keyboard` shows the keyboard.

## 2026-12-28: touch works on the G51
- **The touch chip runs under Linux.** Image sha256 begins `120ace2863dd7c44`. Chip ID 7807, program 16.0.7.0 loaded in about 0.2 s, all block CRCs confirmed by the chip.
  XLibre lists it as a touchscreen. Six seconds of recorded events show clean taps and a swipe by the owner, up to two fingers at once.
- First version: the driver refused the firmware file. The file has a record of type 03 (a start address), which the reader did not know. Fixed.
  `tools/test-touch-firmware.sh` now runs the driver's own reader on this computer, on the real file and on damaged ones.
- **Unexplained:** the very first start with touch switched on went back to fastboot. The rescue system then did not appear, and Android overwrote the
  crash log. The same image started normally the next time, and so did the fixed one. To be watched over more starts.
- Not yet checked: that a tap lands in the right place, the menu, the on-screen keyboard.

## 2026-12-28: touch driver written, not yet tried on the phone
- The touch chip is part of the display chip, an ILI7807S. It has no memory for its program, so Linux loads it at every start, over SPI.
- New driver `kernel/patches/0004-ilitek-tddi-spi-touch.patch`, our own, about 500 lines. The register sequence follows Motorola's GPL driver
  `ili9882_mmi`, which the stock firmware loads (`modules.load`). The chip checks each part it was given with a CRC.
- Program: `/vendor/firmware/ILITEK_FW_TM_7807S` from the downloaded stock firmware `-13-12-5-1-7`, one version newer than the one on the phone.
  Version 16.0.7.0, all four block CRCs correct, for a 1080x2460 panel. It is kept in `private/` and built into the kernel image.
- Pins, bus, DMA and interrupt come from the device tree of our own phone: SPI on pins 0 to 3, interrupt 22, reset 21.
- Builds without warnings. The emulator has no such chip, so the driver itself is untested. The other emulator tests pass with this kernel.
- To do later: load the program again when a real panel driver turns the panel off and on.

## 2026-12-28: Devuan and the JWM desktop run on the G51, from the microSD card
- **microSD works.** Seen on the first try: SDR104, 202 MHz, 1.8 V signals. 3 GiB read back identical at about 86 MB/s, 512 MiB written at 33 MB/s
  and read back identical, no errors counted. `tools/write-card.sh` worked on a real 128 GB card.
- **Devuan starts from the card:** 3 starts out of 3, on USB after 10 to 12 seconds, sysvinit is process 1, the filesystem grew to 118 GB,
  about 210 MB of memory used. Two clean restarts from Devuan led to fastboot in about 10 seconds; the filesystem was clean.
- **Desktop:** kernel now uses `simpledrm` in place of `simplefb`, so XLibre can use its normal `modesetting` driver, 1080x2460. "phone" is logged in
  on tty1 and `startx` runs JWM and a terminal, as an ordinary user. The owner confirms that the screen
  shows the same as the picture from QEMU.
- No graphics acceleration (GPU off) and no touch, so nothing can be tapped yet.
- Faults: the clock starts at 1970 at every start (`rtc-pm8xxx` fails). The first two restart attempts were typing errors on our side, not a fault.
- New: `tools/start-devuan.sh`, `tools/devuan-shell.py`, `tools/test-desktop.sh` (picture of the desktop from QEMU).
- The card holds the image of 17:52 with the desktop files copied in; `out/rootfs.ext4` has been rebuilt with them.

## 2026-12-28: microSD slot and start from the card prepared, not yet tried on the phone
- The owner saw penguins and start text on the screen with the clean image of the entry below. So the boot picture driver works on this phone.
- New in the G51 device tree: `sdhc_2`, supplies L22 (2.96 V) and L5 (1.8 to 2.96 V), card detect on pin 94 with pull-up. Voltages, loads, pins,
  drive strengths and tuning values were checked against the device tree of our own phone; all agree.
- New: `tools/write-card.sh` erases a card and writes the Devuan system to it. `out/g51-devuan.img` starts that system; `out/g51-boot.img` still
  stops at the rescue shell. Only a card in the microSD slot can be chosen, never the internal storage.
- Tested in QEMU (`tools/test-card-start.sh`, phone kernel): Devuan starts from the card, finishes its first start and fills the card. With
  another card the rescue system starts. The other three tests still pass. The card writer has only been tested up to its refusals.
- Next on the phone: 1. rescue shell: is the card seen, and does it read back correctly? 2. start Devuan from it.

## 2026-12-28: Linux 7.3.7 runs on the G51, with a root shell over USB
- **Cause of the resets: reserved pins.** `gpio-reserved-ranges` had the G62's list, 13 to 16. Motorola's `pinctrl-holi.c` uses that list only
  for `rhodec` and `pnangn`. All other boards also reserve 45, 46, 56 and 57. The secure side owns them, and Linux reads every pin that
  is not reserved when the pin driver starts. Our mistake: this value was copied from the G62 file and not checked.
- How it was found: with `cpuidle.off=1` the phone stopped at the same place, but the crash log ended with `synchronous external
  abort`, in the second round for drivers that had to wait. The pin driver was next in line.
- **Deep sleep and the supplies were wrong leads.** `cpuidle.off=1` and the placeholder for the core supplies are removed. CPU and cluster
  sleep work (hundreds of uses in 38 seconds). The supplies were released without trouble.
- **Result with the right list: works.** Debug image `4e566503c373c3e8`: USB shell 8 seconds after the start, up for over a minute.
  Clean image, sha256 begins `e60265498dacf277`: **started 3 times out of 3**, USB shell after about 6 seconds, no crash in the logs.
- Tested on this phone: 8 CPUs with frequency scaling and deep sleep, 5.5 GB of memory, USB device mode at high speed, crash log,
  restart to fastboot, 28 temperature sensors (36 to 39 degrees C).
- Loaded but not tested: power and volume keys. The boot picture driver registered `fb0`; the owner has not yet said what the screen shows.
- Not there yet: panel driver, touch, microSD, storage, GPU, charging, modem, sound, Wi-Fi. No watchdog device showed up.
- Known faults: `rtc-pm8xxx` fails (no clock), the ADC on the PMK8350 has no channels set up, `g_mass_storage` complains (built in, not used).
- Logs: `private/hw/linux-2` (debug), `private/hw/clean-1` to `clean-3`.
- Tools: `DEBUG=1 tools/build-g51.sh` builds the image for early crashes. After any restart from our kernel the phone goes to fastboot;
  `fastboot reboot` then starts Android.

## 2026-12-28: G51 kernel, fifth start: crash log read; it stops when CPU deep sleep is set up
- Image sha256 begins `c3b8b4dc60023f0f`. RAM only.
- **The restart note works:** after the reset the phone went to fastboot by itself, 17 seconds after the start. The rescue system then
  read the whole crash log, with no damaged characters: `private/hw/crash-1/console-ramoops-0`. No buttons needed from now on.
- **Last lines, at 1.262 s:** `CPUidle PSCI: Initialized CPU PM domain topology using OSI mode`, `probe of psci with driver
  psci-cpuidle-domain returned 0`. Then nothing. The next driver to be tried would be the one that lets CPUs use deep sleep.
- No CPU reported alive: the first reports are due at 1.35 s. So the phone stopped less than 0.1 s after that line.
- `of_platform_sync_state_init` was never reached, so the supplies are not the cause.
- Our sleep state numbers are the same as the stock ones. The bootloader starts the stock kernel with `lpm_levels.sleep_disabled=1`.
- Next image, not yet started on the phone: the same with `cpuidle.off=1`. Why deep sleep fails here is to be found later, over USB, one
  state at a time. It matters for battery life.

## 2026-12-28: G51 kernel, fourth start: a little further, still no USB; the supply explanation was wrong
- Image sha256 begins `65c928a7fabb5ade`: core supplies claimed by a placeholder. RAM only.
- **Result:** the owner reports that the text went on longer and ended near a `sync_state` line with `returned 0 after 0 usecs`. No USB for
  at least 170 seconds. Then the phone reset and Android gave the reason `watchdog`.
- **Correction:** `sync_state_resume_initcall` releases nothing. It only lowers a counter from 2 to 1. The release comes later, in
  `of_platform_sync_state_init`. So the freeze of the third start is not explained by the supplies, unless the line was the
  later one. The placeholder may have changed only the timing. It stays for now.
- (Corrected later: the times at which Android came back on USB say nothing about the reset. It waits for the owner's code.)
- Next image, not yet started on the phone: `kernel/patches/0003-crash-help.patch` leaves the note for "restart to the bootloader" during
  the start (the same values as Motorola's kernel), so that a reset should end in fastboot, where the rescue system can read
  the crash log. Each CPU also logs every 4 seconds that it is alive, and Linux shows where the first process waits.

## 2026-12-28: G51 kernel, third start: Linux starts, then freezes in its last start steps
- Image sha256 begins `bed6ecec0d3c2c47`, with our early console on the screen. RAM only.
- **Result: the owner saw the text.** The last line was `calling sync_state_resume_initcall`. So Linux started all the way to its last
  start steps, and the early console works on the phone. Reset by the watchdog; Android on USB after 129 seconds.
- In that step, power and clock drivers drop what the bootloader left on and nobody claims. In our device tree nothing claimed a
  supply from `rpmpd`: its only user would have been `gpucc`, which we had switched off. `rpmpd` then asks for level zero on the core
  supplies. The G62 file has about ten users. This is the likely cause, not yet proven on the phone.
- Next image, not yet started on the phone: a placeholder node claims `VDDCX` and `VDDMX` and never starts, so Linux leaves
  the bootloader's levels alone. `kernel/patches/0002-log-sync-state.patch` names each device in this step. Remove the placeholder once
  real users claim the supplies.

## 2026-12-28: G51 kernel, second start: our code runs, Linux freezes before any output
- Image sha256 begins `2af4c97b218622c7`. New: the boot stub draws a white bar and marks the crash log area (`pack.py --marks`), and
  every start step is logged. RAM only.
- **Result: the owner saw the white bar.** So the bootloader runs our stub, and the boot picture is at 0x85200000 as expected. No Linux
  text was reported, no USB. Reset by the watchdog again (`bootreason=watchdog`), Android on USB after 113 seconds.
- In the first start the owner saw only the bootloader, the unlock warning and the Moto logo: no text.
- The crash log was not read. The owner held volume down, but the phone started Android, which overwrites the log. Unknown whether the key
  is checked after a watchdog reset.
- Next image, not yet started on the phone: `kernel/patches/0001-simplefb-earlycon.patch`, our own early console that writes on the boot
  picture from the first moments of Linux. In QEMU, with the screen memory at the G51's address, the text is correct and readable.

## 2026-12-28: first G51 kernel started on the phone: no USB, reset by the watchdog
- `fastboot boot out/g51-boot.img` (image sha256 begins `e5cc80866941d9fa`). The bootloader accepted it. Nothing was flashed.
- **Result: failed.** "old-phone rescue" never appeared on USB. Android was back on USB by itself 92 seconds after the start.
- Restart reason in Android: `watchdog`, power-up reason `0x00008000`. So the system probably hung. A kernel panic is less likely, but
  not excluded. Which part hung is unknown.
- Not shown yet: whether our kernel ran at all, or what was on the screen.
- Android does not let us read the old crash log (`/sys/fs/pstore` is for root only), and it was not in a bug report either.
- Checked on the computer, no fault found: the packed kernel matches the tested one, the stub does the same as the two sibling
  phones' stubs, and nothing is on that is off in the G62 file.
- Next: start it again, go straight to fastboot after the reset, and read the crash log with the rescue system. Its stock kernel uses
  the same crash log area.
- LTE was back within 3 minutes of Android starting.

## 2026-12-28: first G51 kernel built, not yet started on the phone
- `tools/build-g51.sh`: Linux 7.3.7 with the G62 patches and our `kernel/dts/sm4350-motorola-cypfq.dts`, packed as a header v3 image
  behind our own stub (`kernel/boot/`). On: boot picture as screen, USB device mode, keys, crash log. All else is off, storage included.
- Values come from our phone's live device tree. Memory layout is the same as the phone's, and all areas the stock kernel
  reserves are reserved.
- Linux sets a supply to the bottom of its range at start. The G62 file would run `pm6125_l7` (USB PHY) at 0.788 V; the G51's stock
  kernel asks for 0.880 V. So our USB supplies are fixed at the stock values.
- `tools/test-g51-boot.sh` passes in QEMU: stub, packing, built-in device tree and `/init`. The G51's hardware is not tested by it.
- No charger driver: keep runs short and watch the temperature.

## 2026-12-28: first own software on the phone, radio partitions copied
- **The rescue system works on the G51**, first try: `fastboot boot out/rescue-boot.img` (stock kernel 5.4.233 of `-12-5-1-7`, our
  ramdisk, the phone's own older `vendor_boot`). USB serial was up in 5 seconds. Nothing was flashed or mounted.
- **Backup complete:** 75 files, 1.8 GB, in `private/backups/`, all matching the phone, 0 blocks asked for again. Checked again from disk
  afterwards. It includes `modemst1`, `modemst2`, `fsg_a`, `fsg_b`, `fsc`, `persist` and the partition tables. `fsc` is blank. Made after
  the unlock, so it shows the state after it. **There is only one copy, on the same computer.**
- **Panel: Tianma**, `mdss_dsi_tm_ili7807s_678_fhd_video`, from the kernel command line.
- The live device tree and boot messages are in `private/hw/`, for the Phase 2 device tree.
- Android started again afterwards.
- **Open problem: the SIM drops out, and Android finds no network after a restart.** The SIM works in another phone. The radio stays on
  and Android has no modem crash record, so the G51's SIM slot is the main suspect; not proven.
  - After the restart that followed the backup: SIM lost and found several times, no LTE.
  - After the owner blew dust out of the slot: steady LTE, about -107 dBm.
  - After one more restart: no network for over 4 minutes, and the SIM lost twice at about 4 minutes. The phone was then off USB
    for 3 minutes 17 seconds. In that time the SIM was detected again, and LTE came 34 seconds later. The owner says
    it worked after they turned Wi-Fi on. Two Wi-Fi toggles over `adb` earlier the same day did not help. LTE has stayed since.
  - The spot by the computer has weak signal, so judge the SIM by whether it stays detected, not by signal strength.
  - Do not count dropouts from `logcat -b radio`: it holds only 2 to 3 minutes, so it misses older ones.

## 2026-12-28: bootloader unlocked
- **Unlocked by the owner** with Motorola's key. `ro.boot.flash.locked=0`, verified boot orange, same Android build, still slot b.
  Android starts normally. Nothing was flashed.
- **Problem: no mobile signal since the unlock.** The TPG SIM is read, an IMEI is present (value not compared) and the radio is on, but
  the modem reports no towers and stays in "searching", with no rejection from a network. Calls worked over LTE earlier the same day.
- Tried, no change: airplane mode on and off, Wi-Fi off and on, one restart (watched for about 2 minutes). With Wi-Fi on it shows
  TPG "in service", but only through Wi-Fi calling (`IWLAN`).
- **Signal came back after the owner took the SIM out and put it back.** With Wi-Fi off it is in service on TPG over LTE, -106 dBm. Wi-Fi is now left off. This points to
  the SIM contact or the modem's start-up, not to the unlock, but is not proof. The owner says it often failed to connect after a
  restart before the unlock too. If Linux finds no signal, reseat the SIM and check Android before blaming Linux.

## 2026-12-28: G51 connected, Android untouched
- `tools/phone-report.sh` works on the real phone. Facts are in docs/HARDWARE.md. Bootloader locked, verified boot green.
- **Outgoing VoLTE call on TPG: works on Android.** Answered call, Wi-Fi off, voice on LTE, `ims` data link connected over the mobile
  network.
- **Incoming VoLTE call on TPG: works on Android.** Same conditions, checked live with the corrected script, 5 of 5 samples.
- **Sound clear both ways on calls, and a text sent and a text received: work on Android**, reported by the owner. The app or
  network path the texts used was not checked.
- **Phase 0 gate: passed, by the owner's decision.** VoLTE calls on TPG work on this G51, so the
  network accepts it for normal calls. TPG was not asked.
- **Calls to 000 are not confirmed.** The owner reports that the government's emergency test worked on it. If that was an alert sent
  to phones, it shows that the phone receives alerts, not that it can call 000. Never test by calling.
- `fastboot oem get_unlock_data` works, with the owner's OEM unlocking switch on. It only reads. The code is in `private/`.
  Bootloader `MBM-3.0-uefi-51fb89de16b-220928`, still `oem_locked`. Whether Motorola will give a key is not known yet.
- **Unlock key: received**, in `private/unlock-key.txt`. Motorola's page works in a browser (sign in from
  https://en-us.support.motorola.com/, then `/app/standalone/bootloader/unlock-your-device-a`). Used later the same day.
- **Android offers no update** ("up to date" on `S2RYAS32.58-13-9-3`), so the phone cannot be brought to a build we can download.
- **Stock firmware:** `S2RYAS32.58-13-12-5-1-7` RETAPAC, from the unofficial mirror, in `private/firmware/`. Newer than the phone, not a
  match. Zip CRCs good, 23 of 23 MD5s match `flashfile.xml`, `vbmeta` signature valid, and `boot`, `vendor_boot` and `dtbo` match the
  hashes it signs. The owner accepts this for going back to Android. Its bootloader has rollback protection, so after
  restoring it, going back to the older build may be impossible. Not flashed, and its scripts were not run.
- `out/rescue-boot.img` built from its kernel, 5.4.233. Not tried on the phone.
- **The G51 (XT2171-2) is not on Vodafone's approved device list** (vodafone.com.au/about/legal/devices, read 2026-12-28; the G62
  XT2223-1 is). The page says a phone off the list may not reach emergency services, and asks for the newest software. TPG Telecom
  gives 28 to 35 days' notice before it blocks a phone that cannot make emergency calls; a blocked phone loses calls, texts and data.
- Reported, unofficial (isthisphoneblocked.net.au, search summary only, undated): XT2171-2 is "not blocked" on Vodafone for two
  ranges of IMEIs, and unknown for a third. Which one this phone is in was not looked up.
- The first version of `phone-report.sh --call` said PASS while the call was only ringing. It now needs an answered call and the
  `ims` link on the mobile network; checked against saved data from both cases.
- Stock firmware: the phone's build, `S2RYAS32.58-13-9-3`, is not on mirrors.lolinet.com in any of 22 channels. The `RETAPAC` folder has
  only newer ones: `S2RYAS32.58-13-12-5-1-4`, `-1-6` and `-1-7`. An official update to one of these would give a matching image, but it
  probably cannot be undone. Not decided. The mirror is unofficial, so check signatures of anything taken from it.

## 2026-12-28: work that needs no phone
Still Phase 0. No phone has been connected, and nothing here has run on phone hardware.

**Kernel.** Linux 7.3.7 with the unmodified G62 patch compiles with `aarch64-linux-gnu-gcc` 14.2 (`tools/build-kernel.sh`): `Image` and
`sm4350-motorola-rhodec.dtb`, one warning (an unused variable in `aw88261.c`). Compile check only. It has the G62's device tree, so
it must not be booted on the G51.
- The published diff does **not** apply as it is. Six of its 92 files are repeats, reached through the symlinks in
  `scripts/dtc/include-prefixes`, and `patch` stops on them. The script leaves them out, so 86 files are changed.
- The published config names an initramfs on its author's computer, and has loadable modules turned off.

**Rescue system for Phase 1** (`docs/RESCUE.md`). Passes in QEMU, with a made-up disk: root shell, every disk read-only, a write is
refused, the wrong phone is refused, all copied partitions identical, disk unchanged. The bootloader, the stock kernel and the
phone's USB are untested.
- Streaming whole partitions over USB serial lost data in most runs, after 1 MB or more. The likely cause is the computer's
  640 KiB serial buffer overflowing; not proven. `backup.py` now asks for 256 KiB at a time and checks the whole partition
  afterwards: three runs of 30 MB with nothing lost. With losses forced by larger blocks, it asked again for 9 blocks and every copy matched.
- The shell waits for Enter. Before that, the computer could echo the prompt back into the root shell as typed text.

**Root filesystem** (`rootfs/build-rootfs.sh`). Devuan excalibur arm64, 384 packages, 755 MB, built without root rights. In QEMU, with a
generic kernel, `tools/test-rootfs.sh` passes: PID 1 is sysvinit, no systemd, SSH and USB serial logins, `usb0` up, apt refuses
`rmtfs` and systemd. XLibre, JWM, onboard and long-press are installed, but no desktop has been started yet. The rule that makes
the internal storage read-only has only been checked for syntax: QEMU has no UFS disk.

## 2026-12-28: project created
Sources cloned and pinned. No phone connected. Nothing has been tested on hardware.

- `linux-7.3.7-rhodec-full.diff` was said here to apply cleanly to Linux 7.3.7, from a dry run. **Wrong: see the next entry.**
  It already contains the `q6voice` call
  audio driver, so `q6voice-sound.diff` is not needed as well.
- `tools/phone-report.sh` was tested against a fake `adb` only, not a real phone.

### Open questions
- Does TPG accept this phone for calls to 000? It is not on Vodafone's approved list.
