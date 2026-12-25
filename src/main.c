/*
 * Bitume -- a retro pseudo-3D road racer for Sailfish OS, two buttons.
 *
 * Hold the phone sideways. Left half of the screen: steer left, right half:
 * steer right, both: brake. The car accelerates on its own. Six zones per
 * lap (prairie, desert, forest, coast, night, snow); every zone gate gives
 * back time. Overtake traffic for points, stay off the grass.
 *
 * Classic segment-based projection (painter's algorithm, back to front),
 * everything drawn with SDL_RenderGeometry: no image assets.
 */

#include "arcade.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include "font.h"

/* ------------------------------------------------------------------ */
/* constants                                                           */

#define STEP (1.0f / 120.0f)
#define LH 360               /* logical (landscape) height in pixels */
#define SEGL 200.0f          /* segment length */
#define ROADW 2000.0f        /* road half width */
#define LANES 3
#define CAMH 1000.0f         /* camera height */
#define FOV 100.0f
#define DRAWDIST 260
#define FOGDENS 5.0f
#define MAXSPEED 12000.0f    /* world units per second */
#define CARW 0.24f           /* car width, in road half-widths */
#define ZONESEGS 1500
#define NZONES 6
#define MAXSEGS (ZONESEGS * NZONES + 1200)
#define MAXCARS 120
#define MAXFINGERS 10
#define MAXVOICES 12
#define PI 3.14159265f

enum { D_NONE, D_TREE, D_PINE, D_BUSH, D_ROCK, D_CACTUS, D_BILLBOARD,
       D_CHEVL, D_CHEVR, D_LAMP, D_UMBRELLA, D_SNOWPINE };
enum { S_TITLE, S_COUNT, S_RACE, S_OVER, S_PAUSE };

typedef struct { float x, y, z; float sx, sy, sw, scale; } pt_t;

typedef struct {
  pt_t p1, p2;
  float curve;
  int zone;          /* 0..NZONES-1 */
  int dark;          /* alternating colour band */
  int gate;          /* zone gate (checkpoint) or start line */
  signed char deco[2];
  float decoOff[2];
  float fog;
  int drawn;         /* projected this frame */
} seg_t;

typedef struct {
  float z, offset, speed;
  SDL_Color col;
  int ahead;         /* was ahead of the player last frame (-1: unknown) */
  int seg;           /* segment index, updated before drawing */
} car_t;

typedef struct { SDL_FingerID id; int side; } finger_t;

/* environment palettes, one per zone */
typedef struct {
  const char *name;
  SDL_Color skyTop, skyLow, grass1, grass2, rumble1, rumble2, road1, road2,
            lane, far, near, sun;
  int night, sea;
} env_t;

static const env_t ENVS[NZONES] = {
  { "PRAIRIE", {70,140,225,255}, {185,220,248,255}, {98,172,66,255}, {86,154,58,255},
    {245,245,245,255}, {200,50,50,255}, {112,112,118,255}, {104,104,110,255},
    {240,240,240,255}, {120,150,190,255}, {80,140,80,255}, {255,250,210,255}, 0, 0 },
  { "DESERT", {230,130,60,255}, {250,210,150,255}, {216,182,112,255}, {202,168,100,255},
    {250,250,250,255}, {90,80,70,255}, {132,122,112,255}, {124,114,104,255},
    {250,240,200,255}, {190,120,90,255}, {200,150,100,255}, {255,240,180,255}, 0, 0 },
  { "FORET", {100,160,200,255}, {200,222,230,255}, {48,112,52,255}, {42,100,46,255},
    {240,240,240,255}, {60,60,60,255}, {98,100,104,255}, {92,94,98,255},
    {235,235,200,255}, {90,120,140,255}, {40,90,50,255}, {255,250,220,255}, 0, 0 },
  { "COTE", {60,140,235,255}, {175,218,250,255}, {232,212,162,255}, {222,202,152,255},
    {250,250,250,255}, {40,120,200,255}, {118,118,124,255}, {110,110,116,255},
    {250,250,250,255}, {150,180,210,255}, {120,170,120,255}, {255,250,200,255}, 0, 1 },
  { "NUIT", {8,10,36,255}, {38,40,90,255}, {22,52,32,255}, {18,46,28,255},
    {200,200,200,255}, {170,40,40,255}, {54,54,62,255}, {48,48,56,255},
    {230,230,170,255}, {30,32,70,255}, {16,30,30,255}, {240,240,220,255}, 1, 0 },
  { "NEIGE", {150,175,205,255}, {222,232,242,255}, {236,240,246,255}, {222,228,238,255},
    {200,40,40,255}, {245,245,245,255}, {118,124,134,255}, {110,116,126,255},
    {250,250,250,255}, {170,180,200,255}, {200,210,225,255}, {255,255,235,255}, 0, 0 },
};

/* ------------------------------------------------------------------ */
/* state                                                               */

static SDL_Window *win __attribute__((unused));
static SDL_Renderer *ren;
static SDL_Texture *scene;
static int physW, physH, LW;
static int flip;               /* 1: screen turned the other way */

static seg_t segs[MAXSEGS];
static int nseg;
static int zoneStart[NZONES + 1];
static float trackLen;
static car_t cars[MAXCARS];
static int ncars;

static float camDepth;
static float position;         /* camera z */
static float playerZ;          /* player distance in front of the camera */
static float playerX;          /* -1..1 is the road */
static float speed, playerY;
static float skyOffset;
static float crashTime, shake, bumpTime;
static float carTurn;       /* smoothed steering, -1..1, for the car picture */
static float timeLeft;
static int lap, zoneIdx, score, best, overtakes;
static float distPts;     /* fractional distance points */
static int state = S_TITLE, pausedFrom = S_RACE;
static float stateTime, msgTime, envMix = 1;
static int envFrom, envTo;
static char msg[48];
static int leftHeld, rightHeld;
static finger_t fingers[MAXFINGERS];
static int nfingers;
static char prefPath[512];
static float hills[3][256];
static float stars[60][2];
static float clouds[12][4];   /* x 0..1, y 0..1, size, puffs seed */

/* ------------------------------------------------------------------ */
/* geometry batch                                                      */

static SDL_Vertex *vb;
static int nv, cap;

static void
vtx(float x, float y, SDL_Color c)
{
  if (nv == cap) {
    cap = cap ? cap * 2 : 8192;
    vb = realloc(vb, cap * sizeof *vb);
  }
  vb[nv].position.x = x;
  vb[nv].position.y = y;
  vb[nv].color = c;
  vb[nv].tex_coord.x = vb[nv].tex_coord.y = 0;
  nv++;
}

static void
tri(float x1, float y1, float x2, float y2, float x3, float y3, SDL_Color c)
{
  vtx(x1, y1, c); vtx(x2, y2, c); vtx(x3, y3, c);
}

/* quad: four corners in order */
static void
quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, SDL_Color c)
{
  tri(x1, y1, x2, y2, x3, y3, c);
  tri(x1, y1, x3, y3, x4, y4, c);
}

static void
box(float x, float y, float w, float h, SDL_Color c)
{
  quad(x, y, x + w, y, x + w, y + h, x, y + h, c);
}

/* vertical gradient rectangle */
static void
gradient(float x, float y, float w, float h, SDL_Color top, SDL_Color bottom)
{
  vtx(x, y, top); vtx(x + w, y, top); vtx(x + w, y + h, bottom);
  vtx(x, y, top); vtx(x + w, y + h, bottom); vtx(x, y + h, bottom);
}

/* quad with a vertical colour gradient: corners 1,2 bottom, 3,4 top */
static void
quadG(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4,
      SDL_Color bottom, SDL_Color top)
{
  vtx(x1, y1, bottom); vtx(x2, y2, bottom); vtx(x3, y3, top);
  vtx(x1, y1, bottom); vtx(x3, y3, top); vtx(x4, y4, top);
}

static void
disc(float cx, float cy, float r, SDL_Color c)
{
  int i, n = 20;
  for (i = 0; i < n; i++) {
    float a0 = 2 * PI * i / n, a1 = 2 * PI * (i + 1) / n;
    tri(cx, cy, cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r, c);
  }
}

static void
flush(void)
{
  if (nv) SDL_RenderGeometry(ren, NULL, vb, nv, NULL, 0);
  nv = 0;
}

static SDL_Color
mix(SDL_Color a, SDL_Color b, float k)  /* k=0: a, k=1: b */
{
  SDL_Color c;
  c.r = (Uint8)(a.r + (b.r - a.r) * k);
  c.g = (Uint8)(a.g + (b.g - a.g) * k);
  c.b = (Uint8)(a.b + (b.b - a.b) * k);
  c.a = 255;
  return c;
}

static SDL_Color
rgb(int r, int g, int b)
{
  SDL_Color c = { (Uint8)r, (Uint8)g, (Uint8)b, 255 };
  return c;
}

static SDL_Color
dim(SDL_Color c, float k)
{
  return rgb((int)(c.r * k), (int)(c.g * k), (int)(c.b * k));
}

/* ------------------------------------------------------------------ */
/* text (drawn directly, after the geometry)                           */

static void
rect(float x, float y, float w, float h)
{
  SDL_FRect r = { x, y, w, h };
  SDL_RenderFillRectF(ren, &r);
}

static float
textWidth(const char *s, float sc)
{
  return (float)strlen(s) * 6 * sc - sc;
}

static void
textRaw(const char *s, float x, float y, float sc)
{
  for (; *s; s++, x += 6 * sc) {
    const char *g = font_glyph(*s);
    int i;
    if (!g) continue;
    for (i = 0; i < 35; i++)
      if (g[i] == '#') rect(x + (i % 5) * sc, y + (i / 5) * sc, sc, sc);
  }
}

static void
text(const char *s, float x, float y, float sc, SDL_Color c)
{
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 190);
  textRaw(s, x + 1, y + 1, sc);
  SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
  textRaw(s, x, y, sc);
}

static void
textC(const char *s, float y, float sc, SDL_Color c)
{
  text(s, (LW - textWidth(s, sc)) / 2, y, sc, c);
}

static const SDL_Color WHITE = { 245, 245, 245, 255 };
static const SDL_Color YELLOW = { 255, 214, 64, 255 };
static const SDL_Color RED = { 240, 70, 60, 255 };
static const SDL_Color GREEN = { 120, 230, 100, 255 };

/* ------------------------------------------------------------------ */
/* sound                                                               */

typedef struct { float f0, f1, dur, t, delay, vol, phase; int wave, on; } voice_t;
static voice_t voices[MAXVOICES];
static SDL_AudioDeviceID audio;
static int audioRate = 44100;
static volatile float engineFreq, engineVol, skidVol;
static float enginePhase, enginePhase2;

/* Music: an original 8-bar chiptune loop written for Bitume.
   Lead melody in eighth notes (MIDI numbers, 0 = rest, -1 = hold),
   bass from the chord roots, simple drums. */
static const signed char MELODY[64] = {
  76, -1, 72, 76, 81, -1, 79, 76,     /* Am */
  77, -1, 76, 72, 69, -1, 72,  0,     /* F  */
  79, -1, 76, 79, 84, -1, 83, 79,     /* C  */
  74, -1, 79, -1, 77, 76, 74,  0,     /* G  */
  76, -1, 72, 76, 81, -1, 83, 84,     /* Am */
  81, -1, 79, 77, 76, -1, 72,  0,     /* F  */
  74, 76, 77, 79, 83, -1, 79,  0,     /* G  */
  80, -1, 76, -1, 71, -1, 76,  0,     /* E  */
};
static const signed char ROOTS[8] = { 45, 41, 48, 43, 45, 41, 43, 40 };

typedef struct { float freq, phase, t, dur, vol; int wave; } mvoice_t;
static mvoice_t mLead, mBass, mDrum;
static volatile int musicOn;
static int musicStep;
static float musicClock;

static float
midiFreq(int n)
{
  return 440.0f * powf(2.0f, (n - 69) / 12.0f);
}

static void
musicTick(void)   /* called every sixteenth note */
{
  int step = musicStep % 128, bar = step / 16, inBar = step % 16;

  if (inBar % 2 == 0) {
    int m = MELODY[step / 2];
    if (m > 0) { mLead.freq = midiFreq(m); mLead.t = 0; mLead.dur = 0.0f; mLead.vol = 0.055f; }
    else if (m == 0) mLead.vol = 0;
    /* a note lasts until the next one: dur 0 means "sustain" */
  }
  {
    static const signed char BASS[16] = { 0, -1, 12, -1, 0, -1, 12, -1, 0, -1, 12, -1, 7, -1, 12, -1 };
    if (BASS[inBar] >= 0) {
      mBass.freq = midiFreq(ROOTS[bar] + BASS[inBar]);
      mBass.t = 0; mBass.dur = 0.11f; mBass.vol = 0.09f;
    }
  }
  if (inBar == 0 || inBar == 8 || inBar == 10) { mDrum.wave = 0; mDrum.t = 0; mDrum.dur = 0.12f; mDrum.vol = 0.16f; }
  else if (inBar == 4 || inBar == 12) { mDrum.wave = 2; mDrum.t = 0; mDrum.dur = 0.12f; mDrum.vol = 0.07f; }
  else if (inBar % 2 == 0) { mDrum.wave = 3; mDrum.t = 0; mDrum.dur = 0.03f; mDrum.vol = 0.03f; }
  musicStep++;
}

static float
musicSample(float dt)
{
  float s = 0, k, x;

  musicClock += dt;
  while (musicClock >= 60.0f / 140 / 4) { musicClock -= 60.0f / 140 / 4; musicTick(); }

  /* lead: square with 25 % duty, slight vibrato, soft decay */
  if (mLead.vol > 0) {
    float vib = 1 + 0.004f * sinf(mLead.t * 30);
    mLead.phase += mLead.freq * vib * dt;
    mLead.phase -= floorf(mLead.phase);
    x = mLead.phase < 0.25f ? 1 : -0.33f;
    s += x * mLead.vol * (0.55f + 0.45f * expf(-mLead.t * 6));
    mLead.t += dt;
  }
  /* bass: triangle, short notes */
  if (mBass.t < mBass.dur) {
    k = mBass.t / mBass.dur;
    mBass.phase += mBass.freq * dt;
    mBass.phase -= floorf(mBass.phase);
    s += (4 * fabsf(mBass.phase - 0.5f) - 1) * mBass.vol * (1 - k * k);
    mBass.t += dt;
  }
  /* drums: kick (falling sine), snare and hi-hat (noise) */
  if (mDrum.t < mDrum.dur) {
    k = mDrum.t / mDrum.dur;
    if (mDrum.wave == 0) {
      mDrum.phase += (150 - 110 * k) * dt;
      mDrum.phase -= floorf(mDrum.phase);
      x = sinf(mDrum.phase * 2 * PI);
    }
    else
      x = (float)rand() / RAND_MAX * 2 - 1;
    s += x * mDrum.vol * (1 - k) * (1 - k);
    mDrum.t += dt;
  }
  return s;
}

static void
audioCallback(void *ud, Uint8 *stream, int len)
{
  float *out = (float *)stream;
  int n = len / (int)sizeof(float), i, v;
  float dt = 1.0f / audioRate;

  (void)ud;
  for (i = 0; i < n; i++) {
    float s;
    enginePhase += engineFreq * dt;
    enginePhase -= floorf(enginePhase);
    enginePhase2 += engineFreq * 0.5f * dt;
    enginePhase2 -= floorf(enginePhase2);
    s = ((enginePhase * 2 - 1) * 0.6f + (enginePhase2 < 0.5f ? 0.4f : -0.4f)) * engineVol;
    s += ((float)rand() / RAND_MAX * 2 - 1) * skidVol;
    if (musicOn) s += musicSample(dt);
    for (v = 0; v < MAXVOICES; v++) {
      voice_t *vo = &voices[v];
      float k, f, env, x;
      if (!vo->on) continue;
      if (vo->delay > 0) { vo->delay -= dt; continue; }
      k = vo->t / vo->dur;
      if (k >= 1) { vo->on = 0; continue; }
      f = vo->f0 + (vo->f1 - vo->f0) * k;
      vo->phase += f * dt;
      vo->phase -= floorf(vo->phase);
      env = (1 - k) * (1 - k);
      if (vo->t < 0.004f) env *= vo->t / 0.004f;
      if (vo->wave == 0) x = vo->phase < 0.5f ? 1 : -1;
      else if (vo->wave == 1) x = 4 * fabsf(vo->phase - 0.5f) - 1;
      else x = (float)rand() / RAND_MAX * 2 - 1;
      s += x * env * vo->vol;
      vo->t += dt;
    }
    if (s > 1) s = 1;
    if (s < -1) s = -1;
    out[i] = s;
  }
}

static void
tone(float f0, float f1, float dur, float delay, float vol, int wave)
{
  int v;
  if (!audio) return;
  SDL_LockAudioDevice(audio);
  for (v = 0; v < MAXVOICES; v++) if (!voices[v].on) break;
  if (v == MAXVOICES) v = 0;
  voices[v].f0 = f0; voices[v].f1 = f1; voices[v].dur = dur; voices[v].t = 0;
  voices[v].delay = delay; voices[v].vol = vol; voices[v].wave = wave;
  voices[v].phase = 0; voices[v].on = 1;
  SDL_UnlockAudioDevice(audio);
}

static void
initAudio(void)
{
  SDL_AudioSpec want, have;
  if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return;
  SDL_zero(want);
  want.freq = 44100; want.format = AUDIO_F32SYS; want.channels = 1;
  want.samples = 512; want.callback = audioCallback;
  audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (!audio) return;
  audioRate = have.freq;
  SDL_PauseAudioDevice(audio, 0);
}

static void sndCrash(void) { tone(400, 40, 0.7f, 0, 0.45f, 2); tone(110, 40, 0.5f, 0, 0.3f, 0); }
static void sndBump(void) { tone(180, 90, 0.2f, 0, 0.3f, 2); }
static void sndPass(void) { tone(700, 1000, 0.08f, 0, 0.12f, 1); }
static void sndBeep(int hi) { tone(hi ? 1320 : 660, hi ? 1320 : 660, hi ? 0.5f : 0.2f, 0, 0.25f, 0); }
static void
sndGate(void)
{
  tone(784, 784, 0.12f, 0, 0.2f, 0);
  tone(988, 988, 0.12f, 0.1f, 0.2f, 0);
  tone(1319, 1319, 0.3f, 0.2f, 0.2f, 0);
}

/* ------------------------------------------------------------------ */
/* preferences                                                         */

static void
savePrefs(void)
{
  FILE *f;
  if (!prefPath[0]) return;
  f = fopen(prefPath, "w");
  if (f) { fprintf(f, "%d %d\n", best, flip); fclose(f); }
}

static void
loadPrefs(void)
{
  char *dir = SDL_GetPrefPath("bitume", "bitume");
  FILE *f;
  if (!dir) return;
  snprintf(prefPath, sizeof prefPath, "%sprefs.txt", dir);
  SDL_free(dir);
  f = fopen(prefPath, "r");
  if (f) { if (fscanf(f, "%d %d", &best, &flip) < 1) best = 0; fclose(f); }
}

/* ------------------------------------------------------------------ */
/* track                                                               */

static float frand(float a, float b) { return a + (b - a) * ((float)rand() / RAND_MAX); }
static float easeIn(float a, float b, float p) { return a + (b - a) * p * p; }
static float easeInOut(float a, float b, float p) { return a + (b - a) * (-cosf(p * PI) / 2 + 0.5f); }

static int curZone;

static float lastY(void) { return nseg ? segs[nseg - 1].p2.y : 0; }

static void
addSegment(float curve, float y)
{
  seg_t *s;
  if (nseg >= MAXSEGS) return;
  s = &segs[nseg];
  memset(s, 0, sizeof *s);
  s->p1.z = nseg * SEGL;
  s->p1.y = lastY();
  s->p2.z = (nseg + 1) * SEGL;
  s->p2.y = y;
  s->curve = curve;
  s->zone = curZone;
  s->dark = (nseg / 3) % 2;
  nseg++;
}

static void
addRoad(int enter, int hold, int leave, float curve, float hill)
{
  float y0 = lastY(), y1 = y0 + hill * SEGL;
  int n, total = enter + hold + leave;
  for (n = 0; n < enter; n++) addSegment(easeIn(0, curve, (float)n / enter), easeInOut(y0, y1, (float)n / total));
  for (n = 0; n < hold; n++) addSegment(curve, easeInOut(y0, y1, (float)(enter + n) / total));
  for (n = 0; n < leave; n++) addSegment(easeInOut(curve, 0, (float)n / leave), easeInOut(y0, y1, (float)(enter + hold + n) / total));
}

static int
pickDeco(int env)
{
  int r = rand() % 100;
  switch (env) {
  case 0: return r < 45 ? D_TREE : r < 80 ? D_BUSH : r < 92 ? D_BILLBOARD : D_ROCK;
  case 1: return r < 50 ? D_CACTUS : r < 85 ? D_ROCK : D_BILLBOARD;
  case 2: return r < 70 ? D_PINE : r < 85 ? D_TREE : D_ROCK;
  case 3: return r < 40 ? D_UMBRELLA : r < 75 ? D_BUSH : D_BILLBOARD;
  case 4: return r < 45 ? D_LAMP : r < 85 ? D_TREE : D_BILLBOARD;
  default: return r < 75 ? D_SNOWPINE : D_ROCK;
  }
}

static void
buildTrack(void)
{
  int z, i;

  nseg = 0;
  curZone = 0;
  addRoad(30, 30, 30, 0, 0);           /* start straight */
  for (z = 0; z < NZONES; z++) {
    float k = 1 + 0.12f * z;           /* later zones are curvier */
    curZone = z;
    zoneStart[z] = z == 0 ? 0 : nseg;
    while (nseg < (z + 1) * ZONESEGS) {
      int r = rand() % 100, len = 20 + rand() % 30;
      float hill = (z == 1 || z == 3) ? frand(-15, 15) : frand(-45, 45);
      float c = frand(1.5f, 4.0f) * k * (rand() % 2 ? 1 : -1);
      if (c > 5.5f) c = 5.5f;
      if (c < -5.5f) c = -5.5f;
      if (r < 22) addRoad(len, len, len, 0, rand() % 2 ? hill : 0);
      else if (r < 62) addRoad(len, len, len, c, rand() % 3 ? 0 : hill);
      else if (r < 82) {                /* S bends */
	addRoad(len, len / 2, len, c, 0);
	addRoad(len, len / 2, len, -c, 0);
      }
      else addRoad(len, len, len, 0, hill * 1.4f);
    }
  }
  /* back down to the start height, so the lap loops smoothly */
  curZone = NZONES - 1;
  addRoad(60, 60, 60, 0, -lastY() / SEGL);
  zoneStart[NZONES] = nseg;
  trackLen = nseg * SEGL;

  for (i = 0; i < nseg; i++) {
    seg_t *s = &segs[i];
    int env = s->zone, k;
    for (k = 0; k < NZONES; k++) if (i == zoneStart[k] + 8) s->gate = k + 1;
    if (i < 10 || s->gate) continue;
    if (rand() % 100 < (env == 2 || env == 5 ? 55 : 35)) {
      s->deco[0] = (signed char)pickDeco(env);
      s->decoOff[0] = -frand(1.6f, 3.4f);
    }
    if (rand() % 100 < (env == 2 || env == 5 ? 55 : 35)) {
      s->deco[1] = (signed char)pickDeco(env);
      s->decoOff[1] = frand(1.6f, 3.4f);
    }
    /* chevron signs on the outside of sharp bends */
    if (fabsf(s->curve) > 3.5f && i % 6 == 0) {
      s->deco[s->curve > 0 ? 1 : 0] = s->curve > 0 ? D_CHEVR : D_CHEVL;
      s->decoOff[s->curve > 0 ? 1 : 0] = s->curve > 0 ? 1.45f : -1.45f;
    }
  }
}

static void
placeCars(void)
{
  int i;
  static const SDL_Color COLS[] = {
    {220,60,50,255}, {240,200,40,255}, {60,170,90,255}, {240,240,240,255},
    {150,90,200,255}, {240,130,40,255}, {50,60,70,255}, {90,200,220,255} };
  ncars = 70 + 15 * lap;
  if (ncars > MAXCARS) ncars = MAXCARS;
  for (i = 0; i < ncars; i++) {
    cars[i].z = frand(40, (float)nseg) * SEGL;
    cars[i].offset = (rand() % 3 - 1) * 0.66f + frand(-0.08f, 0.08f);
    cars[i].speed = MAXSPEED * frand(0.25f, 0.55f + 0.03f * lap);
    cars[i].col = COLS[rand() % 8];
    cars[i].ahead = -1;
  }
}

static seg_t *
findSeg(float z)
{
  int i = (int)floorf(z / SEGL) % nseg;
  if (i < 0) i += nseg;
  return &segs[i];
}

static float
gateBonus(void)
{
  float pace = 0.80f + 0.04f * lap;
  if (pace > 0.96f) pace = 0.96f;
  return ZONESEGS * SEGL / (MAXSPEED * pace);
}

static void
say(const char *m)
{
  snprintf(msg, sizeof msg, "%s", m);
  msgTime = 2.0f;
}

static void
newGame(void)
{
  lap = 0;
  score = 0;
  overtakes = 0;
  buildTrack();
  placeCars();
  position = 0;
  playerX = 0;
  speed = 0;
  crashTime = shake = bumpTime = 0;
  zoneIdx = 0;
  timeLeft = gateBonus() + 10;
  envFrom = envTo = 0;
  envMix = 1;
  state = S_COUNT;
  stateTime = 0;
  msgTime = 0;
}

/* ------------------------------------------------------------------ */
/* update                                                              */

static void
gameOver(void)
{
  if (score > best) { best = score; savePrefs(); }
  state = S_OVER;
  stateTime = 0;
  sndBeep(0);
}

static void
updateRace(float dt)
{
  seg_t *ps = findSeg(position + playerZ);
  float sp = speed / MAXSPEED, dx = dt * 2.2f * sp, oldPos = position;
  int braking = leftHeld && rightHeld, i, z;
  float pz;

  timeLeft -= dt;
  if (timeLeft <= 0) { timeLeft = 0; gameOver(); return; }
  if (crashTime > 0) crashTime -= dt;
  if (shake > 0) shake -= dt;
  if (bumpTime > 0) bumpTime -= dt;

  position += speed * dt;
  while (position >= trackLen) position -= trackLen;

  if (!braking && crashTime <= 0) {
    if (leftHeld) playerX -= dx;
    if (rightHeld) playerX += dx;
  }
  /* centrifugal force in bends */
  playerX -= dx * sp * ps->curve * 0.2f;

  if (braking) speed -= MAXSPEED * 0.9f * dt;
  else if (crashTime <= 0) speed += MAXSPEED / 5.5f * dt;

  /* grass slows down, and roadside things are hard */
  if ((playerX < -1 || playerX > 1) && speed > MAXSPEED / 4)
    speed -= MAXSPEED / 1.6f * dt;
  skidVol = (playerX < -1 || playerX > 1) && speed > 500 ? 0.05f : 0;
  if (playerX < -1 || playerX > 1) {
    for (i = 0; i < 2; i++) {
      float off = ps->decoOff[i], half;
      int d = ps->deco[i];
      if (!d) continue;
      half = (d == D_BILLBOARD ? 800 : d == D_LAMP || d == D_CHEVL || d == D_CHEVR ? 200 : 380) / ROADW;
      if (fabsf(playerX - off) < half + CARW / 2) {
	speed = MAXSPEED / 4;
	playerX += off < 0 ? 0.4f : -0.4f;
	crashTime = 0.5f;
	shake = 0.4f;
	sndCrash();
	say("AIE !");
	break;
      }
    }
  }
  if (playerX < -3) playerX = -3;
  if (playerX > 3) playerX = 3;
  if (speed < 0) speed = 0;
  if (speed > MAXSPEED) speed = MAXSPEED;

  /* traffic */
  pz = position + playerZ;
  for (i = 0; i < ncars; i++) {
    car_t *c = &cars[i];
    float rel;
    c->z += c->speed * dt;
    while (c->z >= trackLen) c->z -= trackLen;
    rel = c->z - pz;
    if (rel > trackLen / 2) rel -= trackLen;
    if (rel < -trackLen / 2) rel += trackLen;
    /* collision: car just ahead, in the same place */
    if (rel > 0 && rel < SEGL * 0.8f && speed > c->speed &&
	fabsf(playerX - c->offset) < CARW * 0.9f) {
      speed = c->speed * (c->speed / speed);
      position = c->z - playerZ - SEGL * 0.8f;
      if (position < 0) position += trackLen;
      shake = 0.25f;
      bumpTime = 0.3f;
      sndBump();
      rel = SEGL * 0.8f;
    }
    if (c->ahead == 1 && rel < 0 && rel > -SEGL * 4) {
      overtakes++;
      score += 50;
      sndPass();
    }
    c->ahead = rel > 0;
  }

  /* distance points */
  distPts += speed * dt / 200;
  if (distPts >= 1) { score += (int)distPts; distPts -= (int)distPts; }

  /* zone gates */
  {
    int oldIdx = (int)(findSeg(oldPos + playerZ) - segs);
    int newIdx = (int)(findSeg(position + playerZ) - segs);
    for (z = 0; z < NZONES; z++) {
    int g = zoneStart[z] + 8;
    int crossed = oldIdx <= newIdx ? (g > oldIdx && g <= newIdx) : (g > oldIdx || g <= newIdx);
    if (crossed && z != zoneIdx) {
      char b[48];
      float bonus = gateBonus();
      if (z == 0) {
	lap++;
	placeCars();
	snprintf(b, sizeof b, "TOUR %d  +%d S", lap + 1, (int)bonus);
	score += 2000;
      }
      else
	snprintf(b, sizeof b, "%s  +%d S", ENVS[z].name, (int)bonus);
      timeLeft += bonus;
      score += 500;
      zoneIdx = z;
      say(b);
      sndGate();
    }
    }
  }

  /* sky follows the zone */
  if (ps->zone != envTo) { envFrom = envTo; envTo = ps->zone; envMix = 0; }
  if (envMix < 1) { envMix += dt / 2.5f; if (envMix > 1) envMix = 1; }

  skyOffset += 0.0015f * ps->curve * sp * dt * 60;
  playerY = ps->p1.y + (ps->p2.y - ps->p1.y) * fmodf(position + playerZ, SEGL) / SEGL;
}

static void
update(float dt)
{
  float target = state == S_RACE && !(leftHeld && rightHeld) ? (float)(rightHeld - leftHeld) : 0;
  carTurn += (target - carTurn) * (1 - expf(-8 * dt));
  stateTime += dt;
  if (msgTime > 0) msgTime -= dt;

  if (state == S_COUNT) {
    int before = (int)(stateTime - dt), now = (int)stateTime;
    if (stateTime - dt <= 0 || now != before) sndBeep(now >= 3);
    if (stateTime >= 3) {
      state = S_RACE;
      stateTime = 0;
      if (audio) {
	SDL_LockAudioDevice(audio);
	musicStep = 0; musicClock = 0; mLead.vol = 0;
	SDL_UnlockAudioDevice(audio);
      }
    }
    playerY = segs[0].p1.y;
  }
  else if (state == S_RACE)
    updateRace(dt);
  else if (state == S_OVER && speed > 0) {
    speed -= MAXSPEED / 3 * dt;
    if (speed < 0) speed = 0;
    position += speed * dt;
    while (position >= trackLen) position -= trackLen;
  }
  else if (state == S_TITLE) {
    /* attract mode: drive through the zones on its own */
    seg_t *ps;
    speed = MAXSPEED * 0.6f;
    position += speed * dt;
    while (position >= trackLen) position -= trackLen;
    ps = findSeg(position + playerZ);
    {
      int i;
      for (i = 0; i < ncars; i++) {
	cars[i].z += cars[i].speed * dt;
	while (cars[i].z >= trackLen) cars[i].z -= trackLen;
      }
    }
    playerX += (-ps->curve * 0.06f - playerX) * dt * 2;
    playerY = ps->p1.y;
    skyOffset += 0.0015f * ps->curve * 0.6f * dt * 60;
    if (ps->zone != envTo) { envFrom = envTo; envTo = ps->zone; envMix = 0; }
    if (envMix < 1) { envMix += dt / 2.5f; if (envMix > 1) envMix = 1; }
  }

  musicOn = state == S_RACE;
  if (state == S_RACE || state == S_OVER || state == S_COUNT) {
    engineFreq = 45 + speed / MAXSPEED * 190;
    engineVol = 0.07f + speed / MAXSPEED * 0.05f;
  }
  else { engineVol = 0; skidVol = 0; }
}

/* ------------------------------------------------------------------ */
/* rendering                                                           */

static void
project(pt_t *p, float camX, float camY, float camZ)
{
  float cx = p->x - camX, cy = p->y - camY, cz = p->z - camZ;
  if (cz < 1) cz = 1;
  p->scale = camDepth / cz;
  p->sx = LW / 2.0f + p->scale * cx * LW / 2;
  p->sy = LH / 2.0f - p->scale * cy * LH / 2;
  p->sw = p->scale * ROADW * LW / 2;
}

static void
drawDeco(int d, float x, float y, float s, SDL_Color fogc, float fog, int night)
{
  /* s: pixels per world unit at that distance; (x, y) bottom centre */
#define C(r, g, b) mix(fogc, rgb(r, g, b), fog)
  float u = s;
  switch (d) {
  case D_TREE:
    box(x - 60 * u, y - 500 * u, 120 * u, 500 * u, C(110, 75, 40));
    disc(x, y - 950 * u, 480 * u, night ? C(20, 60, 30) : C(50, 130, 50));
    disc(x - 220 * u, y - 800 * u, 300 * u, night ? C(18, 54, 28) : C(44, 118, 44));
    break;
  case D_PINE: case D_SNOWPINE: {
    SDL_Color g = night ? C(16, 50, 26) : C(30, 96, 46), w = C(245, 248, 252);
    box(x - 50 * u, y - 300 * u, 100 * u, 300 * u, C(100, 70, 40));
    tri(x - 450 * u, y - 300 * u, x + 450 * u, y - 300 * u, x, y - 1100 * u, g);
    tri(x - 350 * u, y - 800 * u, x + 350 * u, y - 800 * u, x, y - 1700 * u, g);
    if (d == D_SNOWPINE) {
      tri(x - 160 * u, y - 1350 * u, x + 160 * u, y - 1350 * u, x, y - 1700 * u, w);
      tri(x - 200 * u, y - 800 * u, x + 200 * u, y - 800 * u, x, y - 1050 * u, w);
    }
    break; }
  case D_BUSH:
    disc(x, y - 200 * u, 260 * u, night ? C(18, 50, 26) : C(70, 150, 60));
    disc(x + 180 * u, y - 150 * u, 180 * u, night ? C(16, 46, 24) : C(60, 136, 52));
    break;
  case D_ROCK:
    quad(x - 380 * u, y, x + 400 * u, y, x + 250 * u, y - 420 * u, x - 280 * u, y - 380 * u, C(128, 120, 112));
    quad(x - 280 * u, y - 380 * u, x + 250 * u, y - 420 * u, x + 80 * u, y - 520 * u, x - 140 * u, y - 500 * u, C(150, 142, 134));
    break;
  case D_CACTUS: {
    SDL_Color g = C(60, 140, 70);
    box(x - 70 * u, y - 1100 * u, 140 * u, 1100 * u, g);
    box(x - 260 * u, y - 650 * u, 190 * u, 90 * u, g);
    box(x - 260 * u, y - 900 * u, 90 * u, 300 * u, g);
    box(x + 70 * u, y - 520 * u, 170 * u, 90 * u, g);
    box(x + 150 * u, y - 780 * u, 90 * u, 300 * u, g);
    break; }
  case D_BILLBOARD: {
    SDL_Color a = C(240, 200, 40), b = C(40, 90, 200), p = C(80, 80, 80);
    box(x - 600 * u, y - 500 * u, 60 * u, 500 * u, p);
    box(x + 540 * u, y - 500 * u, 60 * u, 500 * u, p);
    box(x - 800 * u, y - 1200 * u, 1600 * u, 700 * u, night ? C(230, 230, 200) : C(250, 250, 250));
    box(x - 740 * u, y - 1140 * u, 1480 * u, 250 * u, a);
    box(x - 740 * u, y - 860 * u, 1480 * u, 300 * u, b);
    break; }
  case D_CHEVL: case D_CHEVR: {
    float dir = d == D_CHEVR ? 1 : -1;
    box(x - 30 * u, y - 400 * u, 60 * u, 400 * u, C(70, 70, 70));
    box(x - 220 * u, y - 800 * u, 440 * u, 400 * u, C(250, 210, 30));
    quad(x - dir * 120 * u, y - 760 * u, x - dir * 40 * u, y - 760 * u,
	 x + dir * 120 * u, y - 600 * u, x + dir * 40 * u, y - 600 * u, C(20, 20, 20));
    quad(x + dir * 40 * u, y - 600 * u, x + dir * 120 * u, y - 600 * u,
	 x - dir * 40 * u, y - 440 * u, x - dir * 120 * u, y - 440 * u, C(20, 20, 20));
    break; }
  case D_LAMP:
    box(x - 30 * u, y - 1700 * u, 60 * u, 1700 * u, C(90, 90, 100));
    box(x - 30 * u, y - 1700 * u, (x < LW / 2.0f ? 300 : -300) * u, 50 * u, C(90, 90, 100));
    disc(x + (x < LW / 2.0f ? 300 : -300) * u, y - 1640 * u, 70 * u, night ? rgb(255, 240, 170) : C(200, 200, 200));
    break;
  case D_UMBRELLA: {
    static const SDL_Color uc[] = { {230,60,60,255}, {250,250,250,255} };
    int k;
    box(x - 25 * u, y - 800 * u, 50 * u, 800 * u, C(200, 200, 200));
    for (k = 0; k < 6; k++)
      tri(x, y - 1000 * u, x + (-450 + k * 150) * u, y - 760 * u,
	  x + (-300 + k * 150) * u, y - 760 * u, mix(fogc, uc[k % 2], fog));
    break; }
  }
#undef C
}

/* rear view car; (cx, by) bottom centre, w width in pixels */
static void
drawCar(float cx, float by, float w, SDL_Color col, int brake, float lean, SDL_Color fogc, float fog, int night)
{
  SDL_Color body = mix(fogc, col, fog), dark = mix(fogc, dim(col, 0.65f), fog);
  SDL_Color glass = mix(fogc, rgb(40, 50, 70), fog), black = mix(fogc, rgb(20, 20, 20), fog);
  SDL_Color light = brake || night ? rgb(255, 60, 50) : mix(fogc, rgb(170, 30, 30), fog);
  float h = w;

  box(cx - w * 0.55f, by - h * 0.03f, w * 1.1f, h * 0.06f, mix(fogc, rgb(0, 0, 0), fog * 0.4f));
  box(cx - w * 0.48f, by - h * 0.17f, w * 0.18f, h * 0.17f, black);
  box(cx + w * 0.30f, by - h * 0.17f, w * 0.18f, h * 0.17f, black);
  box(cx - w * 0.5f, by - h * 0.36f, w, h * 0.26f, body);
  box(cx - w * 0.5f, by - h * 0.14f, w, h * 0.05f, dark);
  box(cx - w * 0.46f, by - h * 0.31f, w * 0.17f, h * 0.07f, light);
  box(cx + w * 0.29f, by - h * 0.31f, w * 0.17f, h * 0.07f, light);
  box(cx - w * 0.09f, by - h * 0.24f, w * 0.18f, h * 0.06f, mix(fogc, rgb(235, 235, 220), fog));
  quad(cx - w * 0.42f, by - h * 0.36f, cx + w * 0.42f, by - h * 0.36f,
       cx + w * 0.30f + lean, by - h * 0.58f, cx - w * 0.30f + lean, by - h * 0.58f, body);
  quad(cx - w * 0.35f, by - h * 0.37f, cx + w * 0.35f, by - h * 0.37f,
       cx + w * 0.26f + lean, by - h * 0.55f, cx - w * 0.26f + lean, by - h * 0.55f, glass);
  if ((brake || night) && fog > 0.3f) {
    /* glow of the rear lights */
    SDL_Color g = { 255, 60, 40, (Uint8)(60 * fog) };
    box(cx - w * 0.52f, by - h * 0.34f, w * 0.27f, h * 0.13f, g);
    box(cx + w * 0.25f, by - h * 0.34f, w * 0.27f, h * 0.13f, g);
  }
}

/* the open cabin of the player's car, seen from behind: a driver with a
   cap, a passenger with long auburn hair and a yellow scarf that fly in
   the wind (more with speed) */
static void __attribute__((unused))
drawCrew(float cx, float by, float w, float lean)
{
  float t = SDL_GetTicks() / 1000.0f, wind = speed / MAXSPEED;
  (void)lean;
  float h = w, hy = by - h * 0.53f, r = w * 0.068f;
  float dx = cx - w * 0.17f, px = cx + w * 0.17f;
  SDL_Color skin = rgb(224, 172, 130), dark = rgb(25, 25, 30);
  SDL_Color hair = rgb(150, 62, 30), hairHi = rgb(190, 90, 45);
  SDL_Color scarf = rgb(250, 205, 40), scarfDark = rgb(215, 165, 20);
  int i;

  /* shoulders: green shirt for the driver, white top for the passenger */
  quad(dx - w * 0.13f, by - h * 0.38f, dx + w * 0.13f, by - h * 0.38f,
       dx + w * 0.10f, by - h * 0.47f, dx - w * 0.10f, by - h * 0.47f, rgb(40, 130, 90));
  quad(px - w * 0.12f, by - h * 0.38f, px + w * 0.12f, by - h * 0.38f,
       px + w * 0.09f, by - h * 0.46f, px - w * 0.09f, by - h * 0.46f, rgb(240, 240, 235));
  /* heads */
  disc(dx, hy, r, skin);
  disc(px, hy + h * 0.005f, r * 0.95f, skin);
  /* driver: short dark hair under a cap worn backwards */
  disc(dx, hy - r * 0.15f, r * 0.98f, rgb(60, 40, 30));
  quad(dx - r, hy - r * 0.2f, dx + r, hy - r * 0.2f, dx + r * 0.9f, hy - r * 1.05f, dx - r * 0.9f, hy - r * 1.05f, rgb(30, 90, 170));
  box(dx - r * 0.45f, hy - r * 0.2f, r * 0.9f, r * 0.35f, rgb(20, 60, 130));
  /* passenger: long hair, strands streaming to the side in the wind */
  disc(px, hy - r * 0.1f, r * 1.02f, hair);
  quad(px - r, hy, px + r, hy, px + r * 0.9f, hy + r * 1.3f, px - r * 0.8f, hy + r * 1.3f, hair);
  for (i = 0; i < 5; i++) {
    float k = (float)i / 4;
    float ry = hy - r * 0.6f + k * r * 1.8f;
    float len = w * (0.05f + 0.16f * wind) * (1.1f - k * 0.4f);
    float wave = sinf(t * (9 + 6 * wind) + i * 1.3f) * w * 0.025f * (0.3f + wind);
    tri(px + r * 0.6f, ry - r * 0.25f, px + r * 0.6f, ry + r * 0.3f,
	px + r * 0.6f + len, ry + wave + len * 0.25f, i % 2 ? hairHi : hair);
  }
  /* yellow scarf knotted at the neck, its end flapping */
  box(px - r * 0.8f, hy + r * 0.8f, r * 1.6f, r * 0.45f, scarf);
  {
    float wave = sinf(t * (11 + 8 * wind)) * w * 0.03f * (0.3f + wind);
    float len = w * (0.06f + 0.18f * wind);
    quad(px + r * 0.6f, hy + r * 0.8f, px + r * 0.6f, hy + r * 1.25f,
	 px + r * 0.6f + len, hy + r * 1.4f + wave, px + r * 0.6f + len, hy + r * 0.95f + wave, scarfDark);
  }
  (void)dark;
}

/* ------------------------------------------------------------------ */
/* the very first red sports car (rear view) */
static void
drawFirstRedCar(float cx, float by, float w, int brake, float lean, int night)
{
  SDL_Color red = rgb(205, 30, 30), redDark = rgb(150, 18, 22), redHi = rgb(240, 80, 70);
  SDL_Color black = rgb(18, 18, 20), grey = rgb(60, 60, 66), glass = rgb(30, 40, 60);
  SDL_Color lamp = brake || night ? rgb(255, 90, 60) : rgb(230, 50, 40);
  SDL_Color chrome = rgb(200, 200, 210);
  float h = w;
  int k;

  /* shadow and wide tyres */
  box(cx - w * 0.56f, by - h * 0.025f, w * 1.12f, h * 0.05f, rgb(10, 10, 10));
  box(cx - w * 0.52f, by - h * 0.15f, w * 0.20f, h * 0.15f, black);
  box(cx + w * 0.32f, by - h * 0.15f, w * 0.20f, h * 0.15f, black);
  /* low wide body, with a darker diffuser at the bottom */
  quad(cx - w * 0.52f, by - h * 0.10f, cx + w * 0.52f, by - h * 0.10f,
       cx + w * 0.50f, by - h * 0.30f, cx - w * 0.50f, by - h * 0.30f, red);
  box(cx - w * 0.40f, by - h * 0.12f, w * 0.80f, h * 0.05f, grey);
  for (k = 0; k < 5; k++)
    box(cx - w * 0.30f + k * w * 0.14f, by - h * 0.12f, w * 0.02f, h * 0.05f, black);
  /* twin exhausts */
  disc(cx - w * 0.16f, by - h * 0.095f, w * 0.03f, chrome);
  disc(cx + w * 0.16f, by - h * 0.095f, w * 0.03f, chrome);
  disc(cx - w * 0.16f, by - h * 0.095f, w * 0.018f, black);
  disc(cx + w * 0.16f, by - h * 0.095f, w * 0.018f, black);
  /* light bars on a black band: two slanted blades joined by a thin strip */
  box(cx - w * 0.49f, by - h * 0.285f, w * 0.98f, h * 0.09f, black);
  box(cx - w * 0.46f, by - h * 0.27f, w * 0.92f, h * 0.02f, lamp);
  quad(cx - w * 0.48f, by - h * 0.27f, cx - w * 0.20f, by - h * 0.27f,
       cx - w * 0.24f, by - h * 0.21f, cx - w * 0.48f, by - h * 0.23f, lamp);
  quad(cx + w * 0.20f, by - h * 0.27f, cx + w * 0.48f, by - h * 0.27f,
       cx + w * 0.48f, by - h * 0.23f, cx + w * 0.24f, by - h * 0.21f, lamp);
  box(cx - w * 0.07f, by - h * 0.205f, w * 0.14f, h * 0.05f, rgb(235, 235, 220));
  /* body shoulders and a low, sloping cabin */
  quad(cx - w * 0.50f, by - h * 0.30f, cx + w * 0.50f, by - h * 0.30f,
       cx + w * 0.44f, by - h * 0.36f, cx - w * 0.44f, by - h * 0.36f, redHi);
  quad(cx - w * 0.34f, by - h * 0.36f, cx + w * 0.34f, by - h * 0.36f,
       cx + w * 0.22f + lean, by - h * 0.50f, cx - w * 0.22f + lean, by - h * 0.50f, redDark);
  quad(cx - w * 0.28f, by - h * 0.365f, cx + w * 0.28f, by - h * 0.365f,
       cx + w * 0.19f + lean, by - h * 0.48f, cx - w * 0.19f + lean, by - h * 0.48f, glass);
  /* small ducktail lip on the boot */
  quad(cx - w * 0.44f, by - h * 0.36f, cx + w * 0.44f, by - h * 0.36f,
       cx + w * 0.40f, by - h * 0.39f, cx - w * 0.40f, by - h * 0.39f, redDark);
  if (brake || night) {
    SDL_Color g = { 255, 60, 40, 60 };
    box(cx - w * 0.50f, by - h * 0.30f, w * 1.0f, h * 0.12f, g);
  }
}

/* the player's car as a small 3D model, so that it really turns in    */
/* perspective (yaw) when steering. Car space in metres: x right,      */
/* y up, z forward; origin on the ground under the middle of the car.  */

typedef struct { float x, y, z; } v3_t;

static float c3yaw, c3F, c3ox, c3oy;
#define C3_CAMH 2.3f
#define C3_CAMD 7.0f
#define C3_PITCH (13.0f * PI / 180)

static v3_t
c3rot(v3_t p)  /* yaw the car */
{
  v3_t r;
  float c = cosf(c3yaw), s = sinf(c3yaw);
  r.x = p.x * c + p.z * s;
  r.y = p.y;
  r.z = -p.x * s + p.z * c;
  return r;
}

static void
c3proj(v3_t p, float *sx, float *sy, float *depth)  /* p already yawed */
{
  float vx = p.x, vy = p.y - C3_CAMH, vz = p.z + C3_CAMD;
  float y2 = vy * cosf(C3_PITCH) + vz * sinf(C3_PITCH);
  float z2 = -vy * sinf(C3_PITCH) + vz * cosf(C3_PITCH);
  *sx = c3ox + vx * c3F / z2;
  *sy = c3oy - y2 * c3F / z2;
  if (depth) *depth = z2;
}

typedef struct {
  float sx[4], sy[4];   /* projected corners: bottom-left, bottom-right, top-right, top-left */
  float depth;
  SDL_Color col;
  int part, face;
} c3face_t;

/* one hexahedron: 8 corners (bottom: back-left, back-right, front-right,
   front-left; then top in the same order) */
typedef struct { v3_t c[8]; SDL_Color col; int decal; } c3part_t;

static c3face_t c3faces[80];
static int nc3;

static void
c3addPart(c3part_t *pt, int partIdx)
{
  static const int F[5][4] = {
    { 0, 1, 5, 4 },   /* rear: bottom-left, bottom-right, top-right, top-left */
    { 1, 2, 6, 5 },   /* right side */
    { 3, 0, 4, 7 },   /* left side */
    { 4, 5, 6, 7 },   /* top */
    { 2, 3, 7, 6 },   /* front */
  };
  v3_t w[8], centre = { 0, 0, 0 }, cam = { 0, C3_CAMH, -C3_CAMD };
  int i, f;

  for (i = 0; i < 8; i++) {
    w[i] = c3rot(pt->c[i]);
    centre.x += w[i].x / 8; centre.y += w[i].y / 8; centre.z += w[i].z / 8;
  }
  for (f = 0; f < 5; f++) {
    v3_t a = w[F[f][0]], b = w[F[f][1]], d = w[F[f][3]], n, fc = { 0, 0, 0 };
    float shade, dz = 0;
    c3face_t *o;
    for (i = 0; i < 4; i++) { fc.x += w[F[f][i]].x / 4; fc.y += w[F[f][i]].y / 4; fc.z += w[F[f][i]].z / 4; }
    n.x = (b.y - a.y) * (d.z - a.z) - (b.z - a.z) * (d.y - a.y);
    n.y = (b.z - a.z) * (d.x - a.x) - (b.x - a.x) * (d.z - a.z);
    n.z = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
    /* make it point outward, then keep it only if it faces the camera */
    if (n.x * (fc.x - centre.x) + n.y * (fc.y - centre.y) + n.z * (fc.z - centre.z) < 0) {
      n.x = -n.x; n.y = -n.y; n.z = -n.z;
    }
    if (n.x * (cam.x - fc.x) + n.y * (cam.y - fc.y) + n.z * (cam.z - fc.z) <= 0) continue;
    if (nc3 >= 80) return;
    o = &c3faces[nc3++];
    for (i = 0; i < 4; i++) { c3proj(w[F[f][i]], &o->sx[i], &o->sy[i], &dz); o->depth += dz / 4; }
    {
      float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z) + 1e-6f;
      /* light from above, a little from the left and the front */
      float l = (n.y * 0.8f - n.x * 0.35f - n.z * 0.3f) / len;
      shade = 0.62f + 0.38f * (l > 0 ? l : 0);
    }
    o->col = dim(pt->col, shade);
    o->part = partIdx;
    o->face = f;
  }
}

/* point inside a projected face, u across (0 left .. 1 right), v up */
static void
c3uv(c3face_t *f, float u, float v, float *x, float *y)
{
  float bx = f->sx[0] + (f->sx[1] - f->sx[0]) * u, by = f->sy[0] + (f->sy[1] - f->sy[0]) * u;
  float tx = f->sx[3] + (f->sx[2] - f->sx[3]) * u, ty = f->sy[3] + (f->sy[2] - f->sy[3]) * u;
  *x = bx + (tx - bx) * v;
  *y = by + (ty - by) * v;
}

static void
c3decal(c3face_t *f, float u0, float v0, float u1, float v1, SDL_Color c)
{
  float x1, y1, x2, y2, x3, y3, x4, y4;
  c3uv(f, u0, v0, &x1, &y1); c3uv(f, u1, v0, &x2, &y2);
  c3uv(f, u1, v1, &x3, &y3); c3uv(f, u0, v1, &x4, &y4);
  quad(x1, y1, x2, y2, x3, y3, x4, y4, c);
}

static c3part_t
c3box(float x0, float x1, float y0, float y1, float z0, float z1, float topInset, SDL_Color col)
{
  c3part_t p;
  p.c[0] = (v3_t){ x0, y0, z0 }; p.c[1] = (v3_t){ x1, y0, z0 };
  p.c[2] = (v3_t){ x1, y0, z1 }; p.c[3] = (v3_t){ x0, y0, z1 };
  p.c[4] = (v3_t){ x0 + topInset, y1, z0 + topInset * 0.6f }; p.c[5] = (v3_t){ x1 - topInset, y1, z0 + topInset * 0.6f };
  p.c[6] = (v3_t){ x1 - topInset, y1, z1 }; p.c[7] = (v3_t){ x0 + topInset, y1, z1 };
  p.col = col;
  p.decal = 0;
  return p;
}

/* (sx, by): screen position of the ground under the rear bumper,
   w: rear width in pixels, turn: -1..1 */
static void __attribute__((unused))
drawCar3D(float sx, float by, float w, float turn, int brake, int night)
{
  enum { P_BODY, P_DECK, P_SCREEN, P_WRL, P_WRR, P_WFL, P_WFR, P_HEADL, P_HEADR, NP };
  c3part_t parts[NP];
  SDL_Color red = rgb(205, 30, 30), black = rgb(22, 22, 24), lamp = brake || night ? rgb(255, 90, 60) : rgb(230, 50, 40);
  float rx, ry, rx2, ry2, d;
  int i, j;

  /* calibrate: rear bumper ground point on (sx, by), rear width = w */
  c3yaw = 0; c3F = 1; c3ox = c3oy = 0;
  c3proj((v3_t){ -0.92f, 0, -2.1f }, &rx, &ry, &d);
  c3proj((v3_t){ 0.92f, 0, -2.1f }, &rx2, &ry2, &d);
  c3F = w / (rx2 - rx);
  c3proj((v3_t){ 0, 0, -2.1f }, &rx, &ry, &d);
  c3ox = sx - rx;
  c3oy = by - ry;
  c3yaw = turn * 13.0f * PI / 180;

  parts[P_BODY] = c3box(-0.92f, 0.92f, 0.26f, 0.78f, -2.1f, 2.1f, 0.06f, red);
  parts[P_DECK] = c3box(-0.72f, 0.72f, 0.78f, 0.86f, -1.25f, -0.45f, 0.08f, rgb(170, 22, 26));
  parts[P_SCREEN] = c3box(-0.78f, 0.78f, 0.78f, 1.16f, 0.45f, 0.52f, 0.06f, rgb(80, 100, 130));
  {
    /* slant the windscreen backwards */
    for (i = 4; i < 8; i++) parts[P_SCREEN].c[i].z -= 0.35f;
  }
  parts[P_WRL] = c3box(-0.99f, -0.74f, 0, 0.58f, -1.75f, -1.0f, 0, black);
  parts[P_WRR] = c3box(0.74f, 0.99f, 0, 0.58f, -1.75f, -1.0f, 0, black);
  parts[P_WFL] = c3box(-0.97f, -0.76f, 0, 0.56f, 1.05f, 1.75f, 0, black);
  parts[P_WFR] = c3box(0.76f, 0.97f, 0, 0.56f, 1.05f, 1.75f, 0, black);
  parts[P_HEADL] = c3box(-0.54f, -0.22f, 0.86f, 1.12f, -0.42f, -0.30f, 0.02f, black);
  parts[P_HEADR] = c3box(0.22f, 0.54f, 0.86f, 1.12f, -0.42f, -0.30f, 0.02f, black);

  /* ground shadow */
  {
    v3_t s4[4] = { { -1.05f, 0, -2.2f }, { 1.05f, 0, -2.2f }, { 1.05f, 0, 2.2f }, { -1.05f, 0, 2.2f } };
    float x[4], y[4];
    for (i = 0; i < 4; i++) c3proj(c3rot(s4[i]), &x[i], &y[i], &d);
    quad(x[0], y[0], x[1], y[1], x[2], y[2], x[3], y[3], rgb(12, 12, 12));
  }

  /* parts are convex, so back-face culling hides their own faces; the
     parts themselves go in a fixed far-to-near order (wheels sit under
     the body, the deck and windscreen on top of it) */
  nc3 = 0;
  {
    static const int order[] = { P_WFL, P_WFR, P_WRL, P_WRR, P_BODY, P_DECK, P_SCREEN };
    for (i = 0; i < 7; i++) c3addPart(&parts[order[i]], order[i]);
  }
  (void)j;
  for (i = 0; i < nc3; i++) {
    c3face_t *f = &c3faces[i];
    quad(f->sx[0], f->sy[0], f->sx[1], f->sy[1], f->sx[2], f->sy[2], f->sx[3], f->sy[3], f->col);
    if (f->part == P_BODY && f->face == 0) {
      /* rear panel: light bars, plate, diffuser and exhausts */
      float ex, ey, r = w * 0.03f;
      c3decal(f, 0.01f, 0.58f, 0.99f, 0.86f, black);
      c3decal(f, 0.04f, 0.74f, 0.96f, 0.79f, lamp);
      c3decal(f, 0.02f, 0.62f, 0.27f, 0.80f, lamp);
      c3decal(f, 0.73f, 0.62f, 0.98f, 0.80f, lamp);
      c3decal(f, 0.42f, 0.38f, 0.58f, 0.54f, rgb(235, 235, 220));
      c3decal(f, 0.10f, 0.02f, 0.90f, 0.22f, rgb(60, 60, 66));
      c3uv(f, 0.33f, 0.13f, &ex, &ey); disc(ex, ey, r, rgb(200, 200, 210)); disc(ex, ey, r * 0.6f, black);
      c3uv(f, 0.67f, 0.13f, &ex, &ey); disc(ex, ey, r, rgb(200, 200, 210)); disc(ex, ey, r * 0.6f, black);
      if (brake || night) {
	SDL_Color g = { 255, 60, 40, 60 };
	c3decal(f, -0.02f, 0.55f, 1.02f, 0.90f, g);
      }
    }
    else if (f->part == P_BODY && (f->face == 1 || f->face == 2)) {
      /* dark sill along the sides */
      c3decal(f, 0, 0, 1, 0.15f, rgb(90, 12, 16));
    }
    else if (f->part == P_BODY && f->face == 3) {
      /* sun glint near the rear of the bonnet... of the boot */
      c3decal(f, 0.18f, 0.02f, 0.38f, 0.05f, rgb(255, 190, 180));
    }
  }

  /* crew, placed from the 3D seat positions, then the headrests */
  {
    float hx, hy, ax, ay, bx, bym;
    c3proj(c3rot((v3_t){ 0, 1.22f, -0.2f }), &hx, &hy, &d);
    c3proj(c3rot((v3_t){ -0.9f, 1.22f, -0.2f }), &ax, &ay, &d);
    c3proj(c3rot((v3_t){ 0.9f, 1.22f, -0.2f }), &bx, &bym, &d);
    {
      float wc = sqrtf((bx - ax) * (bx - ax) + (bym - ay) * (bym - ay));
      drawCrew(hx, hy + wc * 0.53f, wc, 0);
    }
    nc3 = 0;
    c3addPart(&parts[P_HEADL], P_HEADL);
    c3addPart(&parts[P_HEADR], P_HEADR);
    for (i = 0; i < nc3; i++) {
      c3face_t *f = &c3faces[i];
      quad(f->sx[0], f->sy[0], f->sx[1], f->sy[1], f->sx[2], f->sy[2], f->sx[3], f->sy[3], f->col);
    }
  }
}

/* the player's car: an original low red sports car, rear view (flat
   version, kept for reference) */
static void __attribute__((unused))
drawSportsCar(float cx, float by, float w, int brake, float lean, int night)
{
  SDL_Color red = rgb(205, 30, 30), redDark = rgb(150, 18, 22), redHi = rgb(240, 80, 70);
  SDL_Color black = rgb(18, 18, 20), grey = rgb(60, 60, 66);
  SDL_Color lamp = brake || night ? rgb(255, 90, 60) : rgb(230, 50, 40);
  SDL_Color chrome = rgb(200, 200, 210);
  float h = w;
  int k;

  /* shadow and wide tyres */
  box(cx - w * 0.56f, by - h * 0.025f, w * 1.12f, h * 0.05f, rgb(10, 10, 10));
  box(cx - w * 0.52f, by - h * 0.15f, w * 0.20f, h * 0.15f, black);
  box(cx + w * 0.32f, by - h * 0.15f, w * 0.20f, h * 0.15f, black);
  /* low wide body, with a darker diffuser at the bottom */
  quadG(cx - w * 0.52f, by - h * 0.10f, cx + w * 0.52f, by - h * 0.10f,
	cx + w * 0.50f, by - h * 0.30f, cx - w * 0.50f, by - h * 0.30f, rgb(150, 20, 24), red);
  /* side reflections */
  quadG(cx - w * 0.52f, by - h * 0.10f, cx - w * 0.44f, by - h * 0.10f,
	cx - w * 0.43f, by - h * 0.30f, cx - w * 0.50f, by - h * 0.30f, rgb(120, 14, 18), rgb(180, 30, 30));
  quadG(cx + w * 0.44f, by - h * 0.10f, cx + w * 0.52f, by - h * 0.10f,
	cx + w * 0.50f, by - h * 0.30f, cx + w * 0.43f, by - h * 0.30f, rgb(120, 14, 18), rgb(180, 30, 30));
  box(cx - w * 0.40f, by - h * 0.12f, w * 0.80f, h * 0.05f, grey);
  for (k = 0; k < 5; k++)
    box(cx - w * 0.30f + k * w * 0.14f, by - h * 0.12f, w * 0.02f, h * 0.05f, black);
  /* twin exhausts */
  disc(cx - w * 0.16f, by - h * 0.095f, w * 0.03f, chrome);
  disc(cx + w * 0.16f, by - h * 0.095f, w * 0.03f, chrome);
  disc(cx - w * 0.16f, by - h * 0.095f, w * 0.018f, black);
  disc(cx + w * 0.16f, by - h * 0.095f, w * 0.018f, black);
  /* light bars on a black band: two slanted blades joined by a thin strip */
  box(cx - w * 0.49f, by - h * 0.285f, w * 0.98f, h * 0.09f, black);
  box(cx - w * 0.46f, by - h * 0.27f, w * 0.92f, h * 0.02f, lamp);
  quad(cx - w * 0.48f, by - h * 0.27f, cx - w * 0.20f, by - h * 0.27f,
       cx - w * 0.24f, by - h * 0.21f, cx - w * 0.48f, by - h * 0.23f, lamp);
  quad(cx + w * 0.20f, by - h * 0.27f, cx + w * 0.48f, by - h * 0.27f,
       cx + w * 0.48f, by - h * 0.23f, cx + w * 0.24f, by - h * 0.21f, lamp);
  box(cx - w * 0.07f, by - h * 0.205f, w * 0.14f, h * 0.05f, rgb(235, 235, 220));
  /* body shoulders and a low, sloping cabin */
  quadG(cx - w * 0.50f, by - h * 0.30f, cx + w * 0.50f, by - h * 0.30f,
	cx + w * 0.44f, by - h * 0.36f, cx - w * 0.44f, by - h * 0.36f, red, redHi);
  /* sun glint on the shoulder line */
  box(cx - w * 0.30f, by - h * 0.352f, w * 0.18f, h * 0.008f, rgb(255, 190, 180));
  drawCrew(cx, by, w, lean);
  /* small ducktail lip on the boot */
  quad(cx - w * 0.44f, by - h * 0.36f, cx + w * 0.44f, by - h * 0.36f,
       cx + w * 0.40f, by - h * 0.39f, cx - w * 0.40f, by - h * 0.39f, redDark);
  if (brake || night) {
    SDL_Color g = { 255, 60, 40, 60 };
    box(cx - w * 0.50f, by - h * 0.30f, w * 1.0f, h * 0.12f, g);
  }
}

static void
drawBackground(const env_t *e0, const env_t *e1, float k)
{
  SDL_Color top = mix(e0->skyTop, e1->skyTop, k), low = mix(e0->skyLow, e1->skyLow, k);
  SDL_Color farC = mix(e0->far, e1->far, k), nearC = mix(e0->near, e1->near, k);
  int night = (k < 0.5f ? e0 : e1)->night, sea = (k < 0.5f ? e0 : e1)->sea, l, i;
  float horizon = LH / 2.0f + 4;

  gradient(0, 0, LW, horizon + 2, top, low);
  if (night) {
    for (i = 0; i < 60; i++)
      box(fmodf(stars[i][0] * LW - skyOffset * LW * 0.2f + LW * 10, LW), stars[i][1] * horizon * 0.8f, 1, 1, rgb(230, 230, 255));
    disc(LW * 0.78f, LH * 0.14f, LH * 0.05f, rgb(240, 240, 220));
  }
  else
    disc(LW * 0.25f, LH * 0.13f, LH * 0.06f, mix(e0->sun, e1->sun, k));

  /* clouds: flat-bottomed puffs drifting slowly, with parallax in bends */
  {
    SDL_Color cw = night ? rgb(50, 52, 90) : rgb(250, 250, 252);
    SDL_Color cs = night ? rgb(36, 38, 72) : mix(low, rgb(255, 255, 255), 0.35f);
    float drift = SDL_GetTicks() / 1000.0f * 0.004f;
    int few = (k < 0.5f ? e0 : e1) == &ENVS[1];   /* desert: clear sky */
    for (i = 0; i < (few ? 3 : 12); i++) {
      float sz = clouds[i][2] * LH * 0.05f, depth = 0.4f + clouds[i][1] * 0.6f;
      float cx = fmodf(clouds[i][0] - skyOffset * 0.3f * depth + drift * depth + 10, 1.2f) * LW - LW * 0.1f;
      float cy = horizon * (0.1f + clouds[i][1] * 0.6f);
      int p;
      for (p = 0; p < 5; p++) {
	float ox = (p - 2) * sz * 0.8f, r = sz * (p == 2 ? 1.0f : p == 1 || p == 3 ? 0.8f : 0.55f);
	float oy = -r * 0.45f + sinf(clouds[i][3] + p) * sz * 0.1f;
	disc(cx + ox, cy + oy, r, cw);
      }
      /* flat, slightly darker base */
      box(cx - sz * 2.2f, cy, sz * 4.4f, sz * 0.35f, cs);
      box(cx - sz * 2.0f, cy - sz * 0.3f, sz * 4.0f, sz * 0.35f, cw);
    }
  }

  /* two layers of hills with parallax */
  for (l = 0; l < 2; l++) {
    SDL_Color c = l == 0 ? farC : nearC;
    float speedK = l == 0 ? 0.25f : 0.5f, amp = l == 0 ? LH * 0.16f : LH * 0.09f;
    int n = 64;
    if (sea && l == 1) {
      box(0, horizon - LH * 0.03f, LW, LH * 0.05f, rgb(40, 110, 190));
      continue;
    }
    for (i = 0; i < n; i++) {
      float x0 = (float)i / n * LW, x1 = (float)(i + 1) / n * LW;
      float off = skyOffset * speedK * 256;
      int j0 = ((int)floorf(i * 256.0f / n + off) % 256 + 256) % 256;
      int j1 = ((int)floorf((i + 1) * 256.0f / n + off) % 256 + 256) % 256;
      quad(x0, horizon, x1, horizon, x1, horizon - hills[l][j1] * amp,
	   x0, horizon - hills[l][j0] * amp, c);
    }
  }
}

static void
renderWorld(void)
{
  seg_t *base = findSeg(position), *s;
  float basePct = fmodf(position, SEGL) / SEGL;
  float x = 0, dx = -(base->curve * basePct);
  float camY = playerY + CAMH;
  int n, i;
  const env_t *e0 = &ENVS[envFrom], *e1 = &ENVS[envTo];
  int night = (envMix < 0.5f ? e0 : e1)->night;
  int baseIdx = (int)(base - segs);
  static int order[DRAWDIST];
  float maxy = LH;

  drawBackground(e0, e1, envMix);
  for (i = 0; i < ncars; i++) cars[i].seg = (int)(findSeg(cars[i].z) - segs);

  /* project front to back */
  for (n = 0; n < DRAWDIST; n++) {
    int idx = (baseIdx + n) % nseg;
    float looped = idx < baseIdx ? trackLen : 0;
    s = &segs[idx];
    s->p1.x = s->p2.x = 0;
    project(&s->p1, playerX * ROADW - x, camY, position - looped);
    project(&s->p2, playerX * ROADW - x - dx, camY, position - looped);
    x += dx;
    dx += s->curve;
    s->fog = 1.0f / expf((float)n / DRAWDIST * n / DRAWDIST * FOGDENS);
    s->drawn = !(s->p1.z - position + looped <= camDepth || s->p2.sy >= maxy + 0.5f || s->p2.sy >= s->p1.sy + 0.01f);
    if (s->p1.z - position + looped <= camDepth) s->drawn = -1;
    if (s->drawn == 1) maxy = s->p2.sy;
    order[n] = idx;
  }

  /* draw back to front: road, then what stands on it */
  for (n = DRAWDIST - 1; n >= 0; n--) {
    const env_t *e;
    SDL_Color fogc, grass, rumble, road, lane;
    float x1, y1, w1, x2, y2, w2, r1, r2, l1, l2;
    s = &segs[order[n]];
    if (s->drawn < 0) continue;
    e = &ENVS[s->zone];
    fogc = mix(e0->skyLow, e1->skyLow, envMix);
    x1 = s->p1.sx; y1 = s->p1.sy; w1 = s->p1.sw;
    x2 = s->p2.sx; y2 = s->p2.sy; w2 = s->p2.sw;

    if (s->drawn == 1) {
      grass = mix(fogc, s->dark ? e->grass2 : e->grass1, s->fog);
      rumble = mix(fogc, s->dark ? e->rumble2 : e->rumble1, s->fog);
      road = mix(fogc, s->dark ? e->road2 : e->road1, s->fog);
      lane = mix(fogc, e->lane, s->fog);
      r1 = w1 / 6; r2 = w2 / 6;
      l1 = w1 / 32; l2 = w2 / 32;
      box(0, y2, LW, y1 - y2 + 1, grass);
      quad(x1 - w1 - r1, y1, x1 - w1, y1, x2 - w2, y2, x2 - w2 - r2, y2, rumble);
      quad(x1 + w1 + r1, y1, x1 + w1, y1, x2 + w2, y2, x2 + w2 + r2, y2, rumble);
      quad(x1 - w1, y1, x1 + w1, y1, x2 + w2, y2, x2 - w2, y2, road);
      if (!s->dark) {
	float lw1 = w1 * 2 / LANES, lw2 = w2 * 2 / LANES, lx1 = x1 - w1 + lw1, lx2 = x2 - w2 + lw2;
	for (i = 1; i < LANES; i++, lx1 += lw1, lx2 += lw2)
	  quad(lx1 - l1 / 2, y1, lx1 + l1 / 2, y1, lx2 + l2 / 2, y2, lx2 - l2 / 2, y2, lane);
      }
      if ((int)(s - segs) < 3) {   /* start line: checkerboard */
	int k;
	for (k = 0; k < 8; k++) {
	  float a = (float)k / 8, b = (float)(k + 1) / 8;
	  quad(x1 - w1 + 2 * w1 * a, y1, x1 - w1 + 2 * w1 * b, y1,
	       x2 - w2 + 2 * w2 * b, y2, x2 - w2 + 2 * w2 * a, y2,
	       ((k + (int)(s - segs)) % 2) ? rgb(20, 20, 20) : rgb(240, 240, 240));
	}
      }
    }

    /* roadside decoration */
    for (i = 0; i < 2; i++)
      if (s->deco[i]) {
	float sc = s->p1.scale * LW / 2;
	float dxp = x1 + sc * s->decoOff[i] * ROADW;
	if (y1 < -50 || dxp < -LW || dxp > 2 * LW) continue;
	drawDeco(s->deco[i], dxp, y1, sc, fogc, s->fog, e->night);
      }

    /* zone gate: two posts and a banner */
    if (s->gate) {
      float sc = s->p1.scale * LW / 2;
      float lx = x1 - 1.25f * ROADW * sc, rx = x1 + 1.25f * ROADW * sc;
      SDL_Color pc = mix(fogc, rgb(60, 60, 70), s->fog);
      SDL_Color bc = mix(fogc, s->gate == 1 ? rgb(230, 60, 50) : rgb(40, 120, 230), s->fog);
      int k;
      box(lx - 60 * sc, y1 - 1600 * sc, 120 * sc, 1600 * sc, pc);
      box(rx - 60 * sc, y1 - 1600 * sc, 120 * sc, 1600 * sc, pc);
      box(lx, y1 - 1600 * sc, rx - lx, 350 * sc, bc);
      for (k = 0; k < 10; k++)
	box(lx + (rx - lx) * k / 10, y1 - 1600 * sc, (rx - lx) / 20, 60 * sc, mix(fogc, rgb(250, 250, 250), s->fog));
    }

    /* traffic on this segment */
    for (i = 0; i < ncars; i++) {
      car_t *c = &cars[i];
      float pct, sc, cx, cy;
      if (c->seg != (int)(s - segs)) continue;
      pct = fmodf(c->z, SEGL) / SEGL;
      sc = (s->p1.scale + (s->p2.scale - s->p1.scale) * pct) * LW / 2;
      cx = x1 + (x2 - x1) * pct + sc * c->offset * ROADW;
      cy = y1 + (y2 - y1) * pct;
      drawCar(cx, cy, CARW * ROADW * sc, c->col, 0, 0, fogc, s->fog, e->night);
    }
  }

  /* the player's car */
  {
    float w = CARW * ROADW * (camDepth / playerZ) * LW / 2;
    float bounce = speed > 100 ? (rand() % 2) * (speed / MAXSPEED) * 1.5f : 0;
    float lean = (rightHeld && !leftHeld ? 1 : leftHeld && !rightHeld ? -1 : 0) * w * 0.06f;
    float sx = (float)LW / 2, sy = LH - 8 - bounce;
    seg_t *ps = findSeg(position + playerZ);
    if (crashTime > 0) sx += sinf(crashTime * 40) * 6;
    if (night) {
      SDL_Color beam = { 255, 250, 200, 40 };
      tri(sx - w * 0.3f, sy - w * 0.3f, sx - w * 1.6f, LH / 2.0f + 10, sx + w * 0.2f, LH / 2.0f + 10, beam);
      tri(sx + w * 0.3f, sy - w * 0.3f, sx - w * 0.2f, LH / 2.0f + 10, sx + w * 1.6f, LH / 2.0f + 10, beam);
    }
    if ((playerX < -1 || playerX > 1) && speed > 1000) {
      SDL_Color dust = mix(ENVS[ps->zone].grass1, rgb(255, 255, 255), 0.4f);
      dust.a = 150;
      box(sx - w * 0.6f + rand() % 6, sy - w * 0.12f - rand() % 8, w * 0.25f, w * 0.12f, dust);
      box(sx + w * 0.35f - rand() % 6, sy - w * 0.12f - rand() % 8, w * 0.25f, w * 0.12f, dust);
    }
    /* the first red sports car */
    drawFirstRedCar(sx, sy, w * 1.1f, leftHeld && rightHeld, lean, night);
  }
}

static void
drawArrows(void)
{
  int i, side;
  float s = LH * 0.08f, cy = LH * 0.88f;
  for (side = -1; side <= 1; side += 2) {
    int held = side < 0 ? leftHeld : rightHeld;
    float cx = side < 0 ? LW * 0.07f : LW * 0.93f;
    SDL_SetRenderDrawColor(ren, 255, 255, 255, held ? 170 : 60);
    for (i = 0; i < (int)s; i++) {
      float h = s - i;
      rect(cx + side * (i - s / 2), cy - h / 2, 1, h);
    }
  }
}

static void
drawHud(void)
{
  char b[64];
  SDL_Color tc = timeLeft < 6 && fmodf(stateTime, 0.5f) < 0.25f ? RED : WHITE;

  text("TEMPS", 8, 6, 1.5f, YELLOW);
  snprintf(b, sizeof b, "%d", (int)ceilf(timeLeft));
  text(b, 8, 19, 4, tc);
  text("SCORE", LW - 8 - textWidth("SCORE", 1.5f), 6, 1.5f, YELLOW);
  snprintf(b, sizeof b, "%d", score);
  text(b, LW - 8 - textWidth(b, 2.5f), 19, 2.5f, WHITE);
  snprintf(b, sizeof b, "TOUR %d  -  %s", lap + 1, ENVS[zoneIdx].name);
  textC(b, 6, 1.5f, YELLOW);
  snprintf(b, sizeof b, "%d", (int)(speed / MAXSPEED * 290));
  text(b, LW - 70 - textWidth(b, 3), LH - 30, 3, WHITE);
  text("KM/H", LW - 66, LH - 18, 1.5f, WHITE);
}

static void
render(void)
{
  char b[64];
  SDL_Rect dst;

  SDL_SetRenderTarget(ren, scene);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
  SDL_RenderClear(ren);

  renderWorld();
  flush();

  if (state == S_TITLE) {
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 110);
    rect(0, 0, LW, LH);
    textC("BITUME", LH * 0.14f, 7, YELLOW);
    snprintf(b, sizeof b, "RECORD %d", best);
    textC(b, LH * 0.38f, 2, WHITE);
    if (fmodf(stateTime, 1.2f) < 0.8f) textC("TOUCHE POUR JOUER", LH * 0.50f, 2, YELLOW);
    textC("GAUCHE / DROITE : TOURNER    LES DEUX : FREINER", LH * 0.64f, 1.5f, WHITE);
    textC("DOUBLE LES VOITURES, PASSE LES PORTIQUES A TEMPS", LH * 0.72f, 1.5f, WHITE);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, 50);
    rect(LW - 110, 4, 106, 26);
    text("PIVOTER", LW - 100, 11, 1.5f, WHITE);
  }
  else {
    drawHud();
    drawArrows();
    if (msgTime > 0 && state == S_RACE)
      textC(msg, LH * 0.25f, 2, msg[0] == 'A' && msg[1] == 'I' ? RED : YELLOW);
    if (state == S_COUNT) {
      int k = 3 - (int)stateTime;
      snprintf(b, sizeof b, "%d", k);
      textC(k > 0 ? b : "GO !", LH * 0.25f, 6, k > 0 ? WHITE : GREEN);
    }
    else if (state == S_OVER) {
      SDL_SetRenderDrawColor(ren, 0, 0, 0, 130);
      rect(0, LH * 0.22f, LW, LH * 0.34f);
      textC("TEMPS ECOULE", LH * 0.25f, 4, RED);
      snprintf(b, sizeof b, "SCORE %d   -   %d VOITURES DOUBLEES", score, overtakes);
      textC(b, LH * 0.40f, 1.5f, WHITE);
      if (score >= best && score > 0) textC("NOUVEAU RECORD !", LH * 0.47f, 2, YELLOW);
    }
    else if (state == S_PAUSE) {
      SDL_SetRenderDrawColor(ren, 0, 0, 0, 140);
      rect(0, 0, LW, LH);
      textC("PAUSE", LH * 0.38f, 5, WHITE);
      textC("TOUCHE POUR REPRENDRE", LH * 0.55f, 2, WHITE);
    }
  }

  /* show the landscape scene on the (portrait) window */
  SDL_SetRenderTarget(ren, NULL);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
  SDL_RenderClear(ren);
  if (physW > physH) {
    SDL_RenderCopy(ren, scene, NULL, NULL);
  } else {
    float ox = shake > 0 ? (float)(rand() % 7 - 3) : 0;
    dst.w = physH;
    dst.h = physW;
    dst.x = (physW - physH) / 2 + (int)ox;
    dst.y = (physH - physW) / 2;
    SDL_RenderCopyEx(ren, scene, NULL, &dst, flip ? 270.0 : 90.0, NULL, SDL_FLIP_NONE);
  }
  SDL_RenderPresent(ren);
}

/* ------------------------------------------------------------------ */
/* setup, input, main                                                  */

static void
layout(void)
{
  SDL_GetRendererOutputSize(ren, &physW, &physH);
  {
    int lw = physW > physH ? physW : physH, lh = physW > physH ? physH : physW;
    LW = LH * lw / lh;
  }
  if (scene) SDL_DestroyTexture(scene);
  scene = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, LW, LH);
  camDepth = 1 / tanf(FOV / 2 * PI / 180);
  playerZ = CAMH * camDepth;
}

/* side of the landscape screen touched: -1 left, 1 right */
static float
logicalX(float nx, float ny)
{
  if (physW > physH) return nx;
  return flip ? 1 - ny : ny;
}

static float
logicalY(float nx, float ny)
{
  if (physW > physH) return ny;
  return flip ? nx : 1 - nx;
}

static void
recountFingers(void)
{
  int i;
  leftHeld = rightHeld = 0;
  for (i = 0; i < nfingers; i++) {
    if (fingers[i].side < 0) leftHeld = 1;
    else rightHeld = 1;
  }
}

static void
tap(float lx, float ly)
{
  if (state == S_TITLE) {
    if (lx > 0.85f && ly < 0.12f) { flip = !flip; savePrefs(); return; }
    if (stateTime > 0.3f) newGame();
  }
  else if (state == S_OVER && stateTime > 1.5f) {
    state = S_TITLE;
    stateTime = 0;
  }
  else if (state == S_PAUSE) state = pausedFrom;
}

static void
handle(SDL_Event *e)
{
  int i;
  switch (e->type) {
  case SDL_FINGERDOWN: {
    float lx = logicalX(e->tfinger.x, e->tfinger.y), ly = logicalY(e->tfinger.x, e->tfinger.y);
    if (nfingers < MAXFINGERS) {
      fingers[nfingers].id = e->tfinger.fingerId;
      fingers[nfingers].side = lx < arcade_option("ARCADE_SPLIT",50,35,65)/100.f ? -1 : 1;
      nfingers++;
    }
    recountFingers();
    tap(lx, ly);
    break; }
  case SDL_FINGERUP:
    for (i = 0; i < nfingers; i++)
      if (fingers[i].id == e->tfinger.fingerId) { fingers[i] = fingers[--nfingers]; break; }
    recountFingers();
    break;
  case SDL_KEYDOWN:
  case SDL_KEYUP:
    if (e->key.repeat) break;
    if (e->key.keysym.sym == SDLK_LEFT) leftHeld = e->type == SDL_KEYDOWN;
    else if (e->key.keysym.sym == SDLK_RIGHT) rightHeld = e->type == SDL_KEYDOWN;
    if (e->type == SDL_KEYDOWN) tap(0.5f, 0.5f);
    break;
  case SDL_WINDOWEVENT:
    if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) layout();
    if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST && (state == S_RACE || state == S_COUNT)) {
      pausedFrom = state;
      state = S_PAUSE;
      nfingers = 0;
      recountFingers();
    }
    break;
  }
}

static void
initWorld(void)
{
  int l, i;
  /* smooth random hill profiles, looping over 256 samples */
  for (l = 0; l < 3; l++) {
    float a[8], p[8];
    for (i = 0; i < 8; i++) { a[i] = frand(0.2f, 1) / (i + 1); p[i] = frand(0, 2 * PI); }
    for (i = 0; i < 256; i++) {
      float v = 0.5f; int k;
      for (k = 0; k < 6; k++) v += a[k] * 0.35f * sinf(2 * PI * (k + 1) * i / 256 + p[k]);
      hills[l][i] = v < 0.05f ? 0.05f : v;
    }
  }
  for (i = 0; i < 60; i++) { stars[i][0] = frand(0, 1); stars[i][1] = frand(0, 1); }
  for (i = 0; i < 12; i++) {
    clouds[i][0] = frand(0, 1); clouds[i][1] = frand(0.05f, 0.75f);
    clouds[i][2] = frand(0.6f, 1.4f); clouds[i][3] = frand(0, 100);
  }
  buildTrack();
  placeCars();
}

#ifndef BITUME_NO_MAIN
int
main(int argc, char **argv)
{
  SDL_Event e;
  Uint64 last, now;
  float acc = 0;
  int running = 1;

  (void)argc; (void)argv;
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
  win = SDL_CreateWindow("Bitume", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
			 540, 1170, SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_RESIZABLE);
  if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
  ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC |
			   SDL_RENDERER_TARGETTEXTURE);
  if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
  if (!ren) { fprintf(stderr, "renderer: %s\n", SDL_GetError()); return 1; }
  SDL_ShowCursor(SDL_DISABLE);

  srand((unsigned)SDL_GetTicks() ^ 0xb17);
  layout();
  loadPrefs();
  initWorld();
  initAudio();

  last = SDL_GetPerformanceCounter();
  while (running) {
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) running = 0;
      else handle(&e);
    }
    now = SDL_GetPerformanceCounter();
    acc += (float)(now - last) / SDL_GetPerformanceFrequency();
    last = now;
    if (acc > 0.25f) acc = 0.25f;
    while (acc >= STEP) {
      if (state != S_PAUSE) update(STEP);
      else stateTime += STEP;
      acc -= STEP;
    }
    render();
    if (state == S_PAUSE) SDL_Delay(50);
  }

  if (score > best) { best = score; savePrefs(); }
  if (audio) SDL_CloseAudioDevice(audio);
  SDL_Quit();
  return 0;
}
#endif
