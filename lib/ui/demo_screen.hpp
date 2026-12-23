#ifndef UI_DEMO_SCREEN_HPP
#define UI_DEMO_SCREEN_HPP

/* Phase 2 test screen: fonts, shapes and both colours, plus a couple of
 * live values so you can see that each refresh shows new data. */

#include <stdint.h>
#include "graphics.hpp"

struct DemoModel {
    uint32_t uptime_s;
    uint32_t frame;
};

void draw_demo_screen(Canvas &c, const DemoModel &m);

#endif
