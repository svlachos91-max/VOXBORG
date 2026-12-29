/* SPDX-License-Identifier: MIT
 * The sample's page: the whole voice of the take in a strip, and the piece around the sample close up. */
static void draw_chop(int32_t by, int32_t bh, uint16_t accent)
{
    const int32_t top = 122 - by, base = top + 51, n = (int32_t)vrec_n, len = (int32_t)chop.n, at = (int32_t)chop.start;
    const int same = n && at + len <= n;            /* the take it came from is (as far as one can tell) still there */
    static int32_t top_l = 255;                     /* the loudest moment fills the height */
    int32_t x, w0, loud = 0;
    mgfx_darken_rect(cv_px, by, bh, 0, 122, 240, 54, 7, 9, 13, 196, 1);
    if (!n && !len) {
        cv_text((240 - text_w(&FONT_XS, "RECORD A VOICE FIRST")) / 2, top + 10, &FONT_XS, "RECORD A VOICE FIRST", C_WHITE);
        cv_text((240 - text_w(&FONT_T, "FX TWICE: VOCODER. THEN REC")) / 2, top + 30, &FONT_T, "FX TWICE: VOCODER. THEN REC", RGB(154, 162, 174));
        return;
    }
    if (n) {
        for (x = 0; x < 222; x++) {
            int32_t i = x * n / 222, e = (x + 1) * n / 222, l = 0;
            do { if (vrec[i][VOC_BANDS + 1u] > l) l = vrec[i][VOC_BANDS + 1u]; } while (++i < e);
            if (l > loud) loud = l;
            l = clamp(l * 9 / top_l, 0, 9) + 1;
            cv_rect(9 + x, top + 12 - l, 1, l, RGB(74, 92, 112));
        }
        if (same && len) {
            const int32_t a = at * 222 / n, w = len * 222 / n;
            cv_rect(9 + a, top + 13, w > 2 ? w : 2, 2, accent);
        }
    }
    if (!n)
        for (x = 0; x < len; x++)
            if (chop_buf[x][VOC_BANDS + 1u] > loud) loud = chop_buf[x][VOC_BANDS + 1u];
    top_l = loud > 24 ? loud : 24;
    w0 = same ? clamp(at + len / 2 - 111, 0, n > 222 ? n - 222 : 0) : 0;
    if (same)
        cv_rect(9 + at - w0, top + 17, len, 35, RGB(32, 37, 46));
    for (x = 0; x < 222; x++) {
        const int32_t i = w0 + x, in = same ? i >= at && i < at + len : x < len;
        int32_t l;
        if (same ? i >= n : x >= len) break;
        l = clamp((same ? vrec[i] : chop_buf[x])[VOC_BANDS + 1u] * 33 / top_l, 0, 33) + 1;
        cv_rect(9 + x, base - l, 1, l, in ? accent : RGB(74, 92, 112));
    }
    if (chop_on() && sung_gates() && !ui.trk_on) {  /* where it is */
        int32_t p = (int32_t)chop_pos;
        if (p < len) {
            if (chop.mode == CHOP_REV) p = len - 1 - p;
            cv_rect(9 + (same ? at - w0 : 0) + p, top + 17, 1, 35, C_WHITE);
        }
    }
}
