/* SPDX-License-Identifier: GPL-3.0-only */
/* Output level audit: songs rendered through the real output path (mix_block -> master chain -> audio.c
 * audio_block, OUT_SHIFT included), MASTER at full, the metronome off. Each scenario writes the DAC's words
 * (int32 L, R: 24-bit) to DIR/NAME.raw and prints its sample peak and RMS in dBFS of the 24-bit DAC.
 *   build/host/level_audit DIR
 * tests/level_audit.py DIR adds true peak (4x oversampled) and integrated loudness (BS.1770). */
#define main hostsim_main
#include "hostsim.c"
#undef main
#define FM1_AUDIO_HALF 0x80u
#define FM1_TICKS_PER_US 1u
static uint32_t host_clock;
static volatile uint32_t t5_nested_ticks;
static uint32_t fm1_ticks(void) { return ++host_clock; }
static uint8_t fm1_audio_pending(void) { return FM1_AUDIO_HALF; }
static void fm1_audio_ack_aux(uint8_t p) { (void)p; }
static uint32_t fm1_audio_free_half(void) { return 0; }
static void fm1_audio_ack_half(void) {}
static void fm1_audio_init(int32_t *b, uint32_t n, void (*isr)(void), uint32_t p) { (void)b; (void)n; (void)isr; (void)p; }
void isr_alnk0(void) {}
#define FELUCCA_UAC 1
static void uac_tap(const int32_t *out, uint32_t n) { (void)out; (void)n; }
static void uac_render_start(void) {}
static void uac_render_end(void) {}
#include "../firmware/src/audio.c"

#define DAC_FS 8388607.0                                /* 24-bit full scale */

static void song_demo(void)                             /* hostsim.c tracks_demo's song, no recording */
{
    static const uint8_t ACID[16] = {45, 45, 57, 45, 0, 48, 45, 55, 45, 0, 57, 52, 45, 48, 0, 50};
    static const uint8_t ACIDF[16] = {1, 0, 2, 0, 0, 0, 1, 2, 0, 0, 1, 0, 0, 2, 0, 1};
    static const uint8_t AM[4] = {57, 60, 64, 67}, FM[4] = {53, 57, 60, 64};
    static const uint8_t LEAD[12] = {76, 0, 0, 79, 0, 0, 81, 0, 79, 0, 76, 0};
    track_t *t1 = &trk[0], *t2 = &trk[1], *t3 = &trk[2], *td = &trk[3];
    uint32_t i;
    memset(trk, 0, sizeof trk);
    memset(&song, 0, sizeof song);
    host_tracks_init();
    song.g[G_BPM] = 120;
    host_preset(t1, 0, 4);
    host_preset(t2, TRK_OLD[1][0], TRK_OLD[1][1]);
    host_preset(t3, 3, 0);
    host_drums(td);
    for (i = 0; i < 16u; i++) {
        uint8_t n = ACID[i];
        put_step(t1, i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, ACIDF[i]);
    }
    t2->p[P_SLEN] = 32;
    t2->p[P_SGATE] = 120;
    for (i = 0; i < 32u; i++)
        put_step(t2, i, i % 16u == 0u ? 4u : 0u, i < 16u ? AM : FM,
                 i % 16u == 0u ? ST_NOTE : i % 16u < 14u ? ST_TIE : ST_REST, 0);
    t3->p[P_SLEN] = 12;
    for (i = 0; i < 12u; i++) {
        uint8_t n = LEAD[i];
        put_step(t3, i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, i == 0u ? SF_ACCENT : 0u);
    }
    for (i = 0; i < 16u; i++) {
        uint8_t n[4];
        uint32_t k = 0;
        if (i % 4u == 0u) n[k++] = 36;
        if (i == 4u || i == 12u) n[k++] = 38;
        if (i % 2u == 0u) n[k++] = i == 14u ? 46 : 42;
        put_step(td, i, k, n, k ? ST_NOTE : ST_REST, i % 4u == 0u ? SF_ACCENT : 0u);
    }
}
static void solo(uint32_t keep)                         /* bit k: track k keeps its level */
{
    uint32_t k;
    for (k = 0; k < NPART; k++)
        if (!((keep >> k) & 1u))
            trk[k].p[P_LEVEL] = 0;
}
static void hot(void)                                   /* worst case: every level and send at the top, CLIP, PUNCH */
{
    uint32_t k;
    for (k = 0; k < NPART; k++) {
        trk[k].p[P_LEVEL] = (int16_t)TP[P_LEVEL].max;
        trk[k].p[P_REV] = (int16_t)TP[P_REV].max;
        trk[k].p[P_DLY] = (int16_t)(TP[P_DLY].max / 2);
    }
    song.g[G_CLIP] = 100;
    song.g[G_PUNCH] = 100;
}

static void stress(void)                                /* past any song: DIST at the top on every track too */
{
    uint32_t k;
    hot();
    for (k = 0; k < NPART; k++)
        trk[k].p[P_DIST] = (int16_t)TP[P_DIST].max;
}
static uint8_t click_on;                                /* run(): the metronome ON at HIGH over the song */
static void stress_click(void) { stress(); click_on = 1; }

static int run(const char *dir, const char *name, void (*setup)(void), uint32_t keep, uint32_t secs)
{
    char path[512];
    FILE *w;
    uint32_t f, i, frames = secs * FS, over = 0;
    double pk = 0, ss = 0;
    int32_t o[2 * CTL];
    song_demo();
    solo(keep);
    click_on = 0;
    if (setup) setup();
    song.master_q12 = master_of_pot(1023);              /* MASTER at its top */
    click_mode = click_on ? CLICK_ON : CLICK_OFF;
    click_lvl = 2;
    transport_req = 1;
    snprintf(path, sizeof path, "%s/%s.raw", dir, name);
    if (!(w = fopen(path, "wb"))) { fprintf(stderr, "level: cannot write %s\n", path); return 1; }
    for (f = 0; f < frames; f += CTL) {
        audio_block(o, CTL);
        for (i = 0; i < 2u * CTL; i++) {
            double a = fabs((double)o[i]);
            if (a > pk) pk = a;
            if (a > DAC_FS) over++;                     /* past the 24-bit word: it would wrap */
            ss += (double)o[i] * o[i];
        }
        fwrite(o, sizeof o[0], 2u * CTL, w);
    }
    fclose(w);
    printf("level: %-12s peak %7.2f dBFS  rms %7.2f dBFS  past 24 bits %u\n", name,
           20 * log10(pk / DAC_FS + 1e-12), 10 * log10(ss / (2.0 * frames) / (DAC_FS * DAC_FS) + 1e-24), over);
    return over != 0;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build/level";
    int bad = 0;
    printf("level: OUT_SHIFT %d (24-bit ceiling %.2f dBFS)\n", OUT_SHIFT,
           20 * log10(32767.0 * (1 << OUT_SHIFT) / DAC_FS));
    bad += run(dir, "demo_mix", 0, 0xFu, 16);
    bad += run(dir, "drums", 0, 0x8u, 8);
    bad += run(dir, "acid_bass", 0, 0x1u, 8);
    bad += run(dir, "pad", 0, 0x2u, 8);
    bad += run(dir, "lead", 0, 0x4u, 8);
    bad += run(dir, "hot_mix", hot, 0xFu, 16);
    bad += run(dir, "stress", stress, 0xFu, 16);
    bad += run(dir, "stress_click", stress_click, 0xFu, 16);
    return bad != 0;
}
