/* ---------------------------------------------------------------------------
 * display.cpp — the display task: banded rendering + ping-pong DMA.
 *
 * Timeline for one plane (B = band, R = render, D = DMA):
 *
 *   CPU:  R0 ── R1 ──────── R2 ──────── R3 ...      (render next band)
 *   DMA:        D0 ──────── D1 ──────── D2 ...      (send previous band)
 *   buf:  [A]   [B]  (D0 uses A)  [A] (D1 uses B) ...
 *
 * Before rendering into a buffer we must be sure the DMA that last used it
 * has finished; before starting a DMA we must wait for the previous one.
 * With two buffers, both conditions collapse into one wait per band.
 *
 * Memory: 2 × 6000 B band buffers = 12 KB instead of 96 KB for full planes.
 * ------------------------------------------------------------------------- */

#include "display/display.hpp"
#include "drivers/epd7in5b.hpp"
#include "drivers/spi2.hpp"
#include "rtos.hpp"
#include "sync.hpp"
#include "logger.hpp"

static uint8_t band_buf[2][panel::BAND_BYTES];

static Semaphore         sem_refresh(0, 1);   /* binary: coalesces requests */
static Scene *volatile   current_scene = nullptr;
static volatile uint32_t frames        = 0;
static volatile bool     busy          = false;   /* panel powered / refreshing */

void display_set_scene(Scene *scene) { current_scene = scene; }
void display_request_refresh(void)   { sem_refresh.signal(); }
uint32_t display_frames_drawn(void)  { return frames; }
bool     display_is_busy(void)       { return busy; }

static void send_plane(Scene &scene, Plane plane)
{
    epd_begin_plane(plane);
    for (int b = 0; b < panel::BAND_COUNT; ++b) {
        uint8_t *buf = band_buf[b & 1];

        Canvas canvas(buf, b * panel::BAND_ROWS, panel::BAND_ROWS, plane);
        canvas.clear();
        scene.draw(canvas);              /* overlaps with DMA of band b-1 */

        if (b > 0)
            epd_wait_data();             /* band b-1 done → its buffer is free too */
        epd_send_data_dma(buf, panel::BAND_BYTES);
    }
    epd_wait_data();                     /* last band */
    epd_end_plane();
}

void display_task(void *)
{
    spi2_init();
    uint32_t last_refresh = 0;
    bool     first        = true;

    while (true) {
        sem_refresh.wait();

        Scene *scene = current_scene;
        if (!scene)
            continue;

        /* Rate limit (skipped for the very first frame after boot). */
        uint32_t since = kernel_ticks() - last_refresh;
        if (!first && since < DISPLAY_MIN_REFRESH_MS)
            task_delay(DISPLAY_MIN_REFRESH_MS - since);
        first = false;

        uint32_t t0 = kernel_ticks();
        busy = true;
        if (!epd_init()) {
            busy = false;
            log_printf("[display] init failed: BUSY stuck low (check wiring/PWR)\r\n");
            last_refresh = kernel_ticks();
            continue;
        }

        scene->prepare();
        send_plane(*scene, Plane::BW);
        send_plane(*scene, Plane::RED);
        uint32_t t_sent = kernel_ticks();

        bool ok = epd_refresh();
        epd_sleep();
        busy = false;
        last_refresh = kernel_ticks();
        frames = frames + 1;

        log_printf("[display] frame %lu: data %lu ms, refresh %lu ms%s\r\n",
                   frames, t_sent - t0, last_refresh - t_sent, ok ? "" : " (BUSY timeout)");
    }
}
