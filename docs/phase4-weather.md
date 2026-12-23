# Phase 4 — Weather on the Display

Goal: show the current weather on the e-paper panel and refresh it
automatically, but repaint only when something visible changed.

```
net_task ──HTTP GET──► OpenWeatherMap
   │  +IPD bytes → HttpResponse → JSON body → weather_parse_owm()
   ▼
ContentModel (mutex) ──sem_content_ready──► app_task
                                              │ changed?
                                              ▼
                                  display_request_refresh() ──► display_task
                                              WeatherScene::prepare/draw
```

| Piece | Files | Host-tested |
| --- | --- | --- |
| `+IPD` raw payload mode | [lib/net/at_engine.cpp](../lib/net/at_engine.cpp) `try_consume_ipd` | ✓ |
| HTTP request + streaming response | [lib/net/http.hpp](../lib/net/http.hpp), [.cpp](../lib/net/http.cpp) | ✓ |
| HTTP over AT (CIPSTART/CIPSEND) | [lib/net/http_client.cpp](../lib/net/http_client.cpp) | ✓ (fake ESP) |
| JSON path lookup | [lib/json.hpp](../lib/json.hpp), [.cpp](../lib/json.cpp) | ✓ |
| Weather model | [lib/weather.hpp](../lib/weather.hpp), [.cpp](../lib/weather.cpp) | ✓ |
| Weather screen | [lib/ui/weather_screen.cpp](../lib/ui/weather_screen.cpp) | preview |
| Content model | [src/app/content.cpp](../src/app/content.cpp) | |
| App task | [src/app/weather_app.cpp](../src/app/weather_app.cpp) | |
| Fetch loop | [src/net/net_task.cpp](../src/net/net_task.cpp) `fetch_weather` | |

---

## 1. Setup

1. Get a free API key at <https://openweathermap.org/api>. New keys take
   up to two hours to activate; until then the API returns HTTP 401.
2. Add the key to `inc/secrets.h`:

   ```c
   #define OWM_API_KEY  "0123456789abcdef..."
   #define WEATHER_CITY "Berlin,DE"
   ```

3. Check the request from a PC first:

   ```bash
   curl "http://api.openweathermap.org/data/2.5/weather?q=Berlin,DE&units=metric&appid=KEY"
   ```

## 2. HTTP through the ESP8266

```
→ AT+CIPSTART="TCP","api.openweathermap.org",80
← CONNECT
← OK
→ AT+CIPSEND=142
← OK
← >                                   (no newline)
→ GET /data/2.5/weather?q=… HTTP/1.0\r\nHost: …\r\n…\r\n\r\n
← Recv 142 bytes
← SEND OK
← +IPD,512:HTTP/1.1 200 OK\r\n…        (raw bytes, no line ending)
← +IPD,94:…"cod":200}
← CLOSED
```

### The `+IPD` problem

`+IPD,<len>:` is followed by exactly `<len>` **raw** bytes. The payload can
contain `\r\n`, `OK`, `ERROR` or anything else, so it must never go
through the line parser. The engine now watches the partial line. When it
looks like `+IPD,…:` (complete at the `:`), it reads `len` bytes by
counting and hands them to an **IPD sink**:

```cpp
at.set_ipd_sink(feed_response, &resp);   // http_client.cpp
```

`tests/test_http.cpp` sends a payload that contains `\r\nOK\r\n` on
purpose, to prove the engine counts bytes instead of parsing them.

### Why HTTP/1.0 + `Connection: close`?

With HTTP/1.0 the server does not use chunked encoding and closes the
socket when done. "Body ends when the ESP prints `CLOSED`" is the simplest
framing possible. The parser still supports `Content-Length` and chunked
bodies, in case a server ignores the hint.

## 3. Streaming HTTP parser — `HttpResponse`

Packets split the response at arbitrary points, even inside `\r\n`. The
parser is a byte-at-a-time state machine, so a split can never confuse it:

```
STATUS_LINE → HEADERS ─┬─ Content-Length → BODY_LENGTH ─┐
                       ├─ chunked        → CHUNK_SIZE ⇄ CHUNK_DATA → TRAILER ─┤→ DONE
                       └─ neither        → BODY_CLOSE (finish() on CLOSED) ─┘
```

The body goes into a caller-supplied buffer (2 KB static in `net_task`)
and is NUL-terminated so the JSON code can use it directly. `overflow()`
reports a body that did not fit; it is never written past the end.

## 4. JSON — `json_get_*("main.temp")`

No DOM and no heap. Each lookup scans the text and skips every value it
does not need:

```cpp
json_get_string(body, "weather[0].description", buf, sizeof buf);  // "light rain"
json_get_fixed (body, "main.temp", 1, &t10);                       // 11.57 → 116
json_get_int   (body, "main.humidity", &h);                        // 81
```

* **Skipper**: `skip_value` can step over any JSON value (string with
  escapes, number, literal, nested object/array). Path lookup is "find
  this member, skip the rest". The recursion depth is capped at 16, so
  malicious input cannot overflow the stack.
* **Fixed point instead of float**: `"21.57"` with 1 decimal becomes
  `216`, rounded half away from zero. Display it with `format_c10()`. Watch
  the sign: `-4 / 10 == 0` in C, so `-0.4` needs special handling (tested).
* The roadmap's `find_json_string()` / `find_json_number()` exist as thin
  wrappers over these.
* The malformed-input tests (truncated, unterminated, missing `:`) all
  fail cleanly under AddressSanitizer.

## 5. Weather model and "has it changed?"

`WeatherData` holds integers only (temperatures ×10, wind ×10).
`weather_display_differs()` compares just the **visible** fields. A new
observation timestamp with the same numbers is not worth a 26-second,
screen-flashing refresh. The `[app] weather unchanged, no refresh` log line
shows this working.

## 6. The screen

```bash
make preview && open build/preview-weather.ppm build/preview-offline.ppm
```

* Big red temperature in `mono64b` (digits, `-` and `.` only). The `°` is
  drawn as a small ring because the fonts are ASCII.
* Icons are drawn from circles and lines and chosen from OWM's icon code
  (`10d` → rain).
* If there is no data yet (boot, offline, bad key), the same scene shows
  "Waiting for weather data" plus the status text. The panel is never
  blank.

## 7. Periodic refresh

* `net_task` fetches as soon as it connects, then every
  `WEATHER_REFRESH_MS` (10 min; OWM updates about that often).
* Between fetches it keeps the Phase 3 link monitoring: poll URCs for 10 s,
  then `AT+CIPSTATUS`.
* `app_task` blocks on `sem_content_ready` and uses **no CPU at all** until
  new data arrives.
* `display_task` enforces its own 180 s minimum between refreshes.
* `task_delay()` (the roadmap's "Implement task_delay()") has existed since
  Phase 1.

## 8. Validation

```
[net] connected, IP 192.168.1.42
[net] GET api.openweathermap.org -> ok, HTTP 200, 512 bytes, 820 ms
[net] body: {"coord":{"lon":13.41,"lat":52.52},"weather":[{"id":500,…
[net] Berlin: -0.5 C, 93%, light rain
[app] weather changed -> refresh
[display] frame 2: data 350 ms, refresh 24000 ms
… 10 min later …
[app] weather unchanged, no refresh
```

* Compare each parsed field with the website or the `curl` output.
* Leave it running for 30+ minutes. `[status]` should keep printing every
  second, and the free-stack numbers should stay steady (no leaks, no
  creeping stack use).
* HTTP 401 shows as `! weather HTTP 401` in the status bar: the key is not
  active yet.

## 9. Limits and next steps

* Plain HTTP only. For HTTPS-only APIs, use the home server from the
  architecture diagram, which fetches over HTTPS and serves the device
  over HTTP.
* Time is the observation time `dt` from the reply. Real wall-clock time
  needs SNTP (`AT+CIPSNTPCFG`), which is Phase 4b in the diagram.
