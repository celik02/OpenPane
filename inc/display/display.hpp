#ifndef DISPLAY_DISPLAY_HPP
#define DISPLAY_DISPLAY_HPP

/* ---------------------------------------------------------------------------
 * display.hpp — display service: owns the panel, SPI2 and the band buffers.
 *
 * The application describes *what* to draw by implementing Scene; the
 * display task decides *when* and handles bands, planes, DMA and BUSY.
 *
 *   class MyScene : public Scene {
 *       Model snap;
 *       void prepare() override { LockGuard g(model_mutex); snap = model; }
 *       void draw(Canvas &c) override { c.text(10, 10, snap.city, mono20, Color::BLACK); }
 *   };
 *   static MyScene scene;
 *   display_set_scene(&scene);
 *   display_request_refresh();      // from any task (or ISR)
 *
 * prepare() runs ONCE per frame, before any band is drawn. Copy shared data
 * there (under its mutex) so draw() — which runs 16 times per frame (8 bands
 * × 2 planes) — sees one consistent snapshot and never holds a lock long.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "graphics.hpp"

class Scene {
public:
    virtual void prepare() {}
    virtual void draw(Canvas &c) = 0;
protected:
    ~Scene() = default;   /* never deleted through a Scene* */
};

/* Rate limit between two refreshes. Waveshare recommends ≥ 180 s for this
 * panel; more frequent full refreshes shorten its life. */
#ifndef DISPLAY_MIN_REFRESH_MS
#define DISPLAY_MIN_REFRESH_MS 180000U
#endif

void display_set_scene(Scene *scene);
void display_request_refresh(void);     /* coalesces: N requests → 1 refresh */
uint32_t display_frames_drawn(void);
/* True from panel power-up to deep sleep. OTA waits for this to clear
 * before resetting, so a refresh is never cut off half-way. */
bool     display_is_busy(void);

/* The task entry; create it with ≥ 512 words of stack. */
void display_task(void *);

#endif /* DISPLAY_DISPLAY_HPP */
