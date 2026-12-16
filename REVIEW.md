# Firmware 1.0 review (branch `fable`)

Review of `main` at `b317043` ("Preparing Release 1.0"): every source file of the firmware, the web pages in `data/`, the web installer and worker in `docs/`, `Build_Release.bat`, the tests and the README.

This file belongs to the review branch. Delete it when you merge.

## Result

The throttle core is in good shape. The pattern maths, the edge-synchronised switching, the RMT hand-over, the RESET# sense and the preset store are careful and I found no bug in them. What I found sits around that core: what happens when something is interrupted (an update, the setup wizard, a restart), and a few bugs in the web pages. All of it is fixed in this branch, one topic per commit.

**The ESP32 build was not compiled here and nothing ran on hardware.** My workspace could not install the ESP32 toolchain. Please compile in the Arduino IDE and run the short hardware checklist below before you tag `v1.1` (1.0 was released from `main` without these fixes). What I could check is listed under "How this was checked".

## Fixed in this branch

| Commit | What was wrong | What changed |
| --- | --- | --- |
| `9c7f121` Release STPCLK# cleanly before a restart | A software restart (Restart button, OTA, Wi-Fi reset, end of setup) does not stop the RMT. The old pattern kept running while the ESP32 booted, and the next boot took the pad away in the middle of a phase. That could cut a STPCLK# phase shorter than 32 µs, which the README says never happens. | `throttleReleaseNow()` goes to full speed through the normal switch; `webTick()` calls it right before `ESP.restart()`. |
| `f6c6cfd` Survive an interrupted update | 1. An upload whose connection dropped left `Update` "running": every later upload failed with `Update.begin() failed` until a restart. 2. A storage image that stopped half-way (Wi-Fi drop, browser closed, PC off) left the device without web pages, or with broken ones, and with no way to upload them again over Wi-Fi. The only way back was USB, with the module taken off the Slotket. | The update is aborted when its connection closes. A marker in the last sector of the storage partition says "image incomplete"; a complete image from any tool overwrites it. While it is there, the storage stays offline and `/` serves a small recovery page that lives in the firmware. The page is also always at `/recovery` and is shown when `index.html` is missing. A failed storage image no longer restarts the device. An interrupted file upload removes its `.tmp` file. |
| `646ea22` Web UI | 1. Dashboard: a throttle state pushed within 800 ms of an own change was dropped for good. A PC reset in that moment left the page showing the old speed while the CPU ran at 100 %. 2. A temperature of `null` stopped the whole telemetry handler. 3. Files page: a file name with `"` or `\` broke rename and delete and could inject markup. 4. The free-space warning blocked uploads while the free space was unknown. | The newest held event is applied after the settle time. Only numbers are shown; the firmware sets the temperature sensor up at boot. Names are passed as JSON strings and escaped. The warning waits for the free space. |
| `ece7b95` Setup wizard | After the credentials were saved, only the wizard's poll of `/api/status` restarted the device. A phone that had left the setup hotspot never polled, and the device stayed in setup mode on the home network. | The device restarts by itself 15 s after joining (a poll still restarts it after 1.5 s). `webRequestReboot()` keeps the earlier of two requests. The wizard treats a 403 from `/api/status` as "joined", and its failure message no longer blames the password for every failure. |
| `b092a5f` Web installer | The installer page, where people actually plug in USB, did not say to take the SuperMini off the HAWK 370 first. | Notice at the top, and steps 1 and 4. |
| `2244f07` Docs | The `.ino` header and the README said every NVS and radio change happens in `loop()`. Presets, the Wi-Fi choices and uploads are written by the web task. | Both now say what runs where. No code change. |
| `342d56f` Files page retry | A failed upload stayed in the queue, could not be removed and blocked adding the same file again. A retry needed a page reload. | Adding the file again replaces the failed entry; failed entries have a remove button. |

Because web pages and firmware both changed, a release needs both files rebuilt (`Build_Release.bat` after *Export Compiled Binary*).

## How this was checked

- `sh test/run_tests.sh`: pattern test and preset test pass (g++ 13, ArduinoJson 7.4.2).
- `hawk_web.cpp` passes a syntax and type check with g++ against stand-in headers for the Arduino, ESPAsyncWebServer and ESP-IDF calls it uses. That catches typos, not a wrong assumption about a library. The calls I added are `request->onDisconnect()`, `Update.isRunning()` / `abort()`, `esp_partition_find_first()` / `_read()` / `_write()` / `_erase_range()`, `request->beginResponse(code, type, const char*)` and `temperatureRead()`.
- The dashboard, Files page, setup wizard and recovery page ran in headless Chrome against a mock device: 28 checks, including a PC reset inside the settle window, two quick speed changes with slow replies, rename and delete of `it's "quoted" & <b>.txt` and `back\slash#1.txt`, a failed upload and its retry, the 403 path of the wizard, and the recovery upload. The same checks fail on `main` for the reset and the quoted names.
- The README's "Firefox from version 151" is right: Web Serial shipped in Firefox 151 for desktop in May 2026.

## Please check on hardware before tagging

1. It compiles (ESP32 core 3.3.8, ESPAsyncWebServer / AsyncTCP from ESP32Async).
2. Throttle at about 50 %, press **Restart** on the dashboard, scope on STPCLK#: the pattern ends on a full phase, then stays released. Same after an OTA.
3. Full update on the Files page (both files): one restart, dashboard back.
4. Start a storage image upload and cut it (switch the phone's Wi-Fi off half-way). Open `hawk370.local`: the recovery page appears. Restart the PC: still the recovery page. Upload `HAWK370_littlefs.bin` there: dashboard back. Presets and Wi-Fi unchanged.
5. Start a firmware upload, cut it, then upload again without restarting: it goes through.
6. Fresh setup: join a network and take the phone off `HAWK370-Setup` right after "Connect to Network". The device is in station mode on your network within about half a minute.
7. `http://hawk370.local/recovery` opens on a healthy device.

## Open points, not changed (your decision)

- **No login, and no cross-site protection.** Anyone on the network (or on the `HAWK370-Setup` hotspot, whose password is public) can change the speed, upload firmware or reset Wi-Fi. A web page open in a browser on the same network could also post a firmware upload to `hawk370.local` blindly (the JSON endpoints only accept a JSON content type, which a foreign page cannot send without the browser asking first; the multipart uploads, `/api/restart` and `/api/factory-reset` have no such barrier). A check that the `Origin` header matches `Host` on POST would close the cross-site part without a login. I did not add it without being able to compile and test it, because a mistake there locks every control.
- **`VT323_Regular.woff2` is still the Vietnamese subset** (93 glyphs, no digits or Latin letters; checked again). The display font never renders. Drop the file and the `@font-face`, or ship the Latin subset.
- **`data/hawk370.webp` is not used by any page on the device** (only `hawk370_transparent.webp` is). 11 KB in every storage image.
- **A crash or watchdog restart** still ends the pattern without edge sync: the RMT keeps running until the next boot's `throttleEarlyPinInit()`. Rare, and one short pulse at worst. It could be closed by doing the edge-synchronised cut in `throttleEarlyPinInit()` when the pad is still routed to the RMT.
- **Two browsers uploading firmware at the same time** share one upload state and can leave `Update` running. Not worth more code in my view.
- **`hardware.throttle` in `/api/system` is not shown anywhere.** If the RMT ever failed to initialise, the dashboard would accept speeds and nothing would happen.
- **Changing the base clock keeps the MHz, not the percent.** At 100 % on 300 MHz, typing 1400 and pressing APPLY gives 300 of 1400 MHz. The page shows it before APPLY, so I read it as intended.
- **Preset names are limited to 32 bytes**, the input field to 32 characters. A name with umlauts can be refused with "Name must be 1-32 characters".
- **Worker:** a malformed `%` in the path throws (Cloudflare error page, not a 400). Cosmetic. `esp-web-tools@10` is loaded from unpkg without a pinned version.

## Looked at and found sound

- `hawk_pattern.*`: timing model, dithering, clamps, NaN handling; the host test covers it well.
- `hawk_throttle.cpp`: cut at a fresh edge inside a critical section, RUN prefix and hand-over checked against a lower-bound timestamp, `rmtFlush()` matching how the IDF driver starts queued transactions, minimum phase honoured across a family change. The two-step locking in `throttleRequestSpeed()` / `throttleRequestConfig()` can only interleave as "loop preempted by the web task", and that order ends in the right state.
- `hawk_reset.cpp`: arming, thresholds with a gap, two-sample confirm, ADC sharing with the rails (the higher-priority task can only lose a sample, never corrupt one), the pin is never an output.
- `hawk_presets.cpp`: record format, bounds in `decode()`, roll-back on a failed write, 100-slot budget against the 20 KB NVS partition.
- `hawk_net.cpp`: non-blocking station mode, AP fallback, credential test posted to `loop()`.
- `partitions.csv`, `Build_Release.bat`, the installer's offsets and the worker's CORS and cache handling.
