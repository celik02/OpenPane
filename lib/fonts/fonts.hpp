#ifndef FONTS_HPP
#define FONTS_HPP

/* Fonts available to the UI. Regenerate with tools/gen_font.py:
 *
 *   python3 tools/gen_font.py --size 14 --name mono14
 *   python3 tools/gen_font.py --size 20 --name mono20
 *   python3 tools/gen_font.py --bold --size 28 --name mono28b
 *   python3 tools/gen_font.py --bold --size 64 --name mono64b --last 0x39
 */

#include "font.hpp"

extern const Font mono14;    /*  8×17  small text, status bar          */
extern const Font mono20;    /* 12×24  body text                       */
extern const Font mono28b;   /* 17×33  headings (bold)                 */
extern const Font mono64b;   /* 39×76  big numbers — ' '..'9' ONLY     */

#endif /* FONTS_HPP */
