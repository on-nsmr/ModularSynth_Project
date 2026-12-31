// Arduino / Mozzi / Adafruit の代役。ピンやライブラリを増やしたらここに足す
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
typedef uint8_t byte;
#define PROGMEM
enum { A0, A1, A2, A3, D6 = 6, D7, D8, D9, D10 };
enum { LOW, HIGH };
enum { INPUT, OUTPUT, INPUT_PULLUP };
#define MOZZI_OUTPUT_PWM 1
#define MOZZI_AUDIO_RATE 32768
#define WHITE 1
#define BLACK 0
#define SSD1306_SWITCHCAPVCC 2

static uint64_t g_samples = 0, g_hold = 0;
static bool g_down[16];
static int g_adc[4] = {512, 0, 0, 0};
static int g_crate = 256;
static uint8_t g_screen[128 * 64];

inline uint32_t mozziMicros() { return (uint32_t)(g_samples * 1000000ULL / MOZZI_AUDIO_RATE); }
inline uint32_t micros() { return mozziMicros(); }
inline uint32_t millis() { return (uint32_t)(g_samples * 1000ULL / MOZZI_AUDIO_RATE); }
inline void delay(uint32_t ms) { g_hold += (uint64_t)ms * MOZZI_AUDIO_RATE / 1000; }
inline void pinMode(int, int) {}
inline int digitalRead(int p) { return g_down[p] ? LOW : HIGH; }
inline long map(long x, long a, long b, long c, long d) { return (x - a) * (d - c) / (b - a) + c; }
template <int BITS> int mozziAnalogRead(int p) { return g_adc[p]; }
inline void startMozzi(int r) { g_crate = r; }
inline void audioHook() {}
inline void randSeed() { srand(1); }
inline int rand(int n) { return n > 0 ? rand() % n : 0; }

struct AudioOutput { int v; AudioOutput clip() { return {v > 511 ? 511 : v < -512 ? -512 : v}; } };
struct MonoOutput { static AudioOutput fromNBit(int bits, int v) { return {bits > 10 ? v >> (bits - 10) : v << (10 - bits)}; } };

#define SIN2048_NUM_CELLS 2048
static int8_t SIN2048_DATA[2048];
template <int CELLS, int RATE> struct Oscil {
  const int8_t *t; uint32_t ph = 0, inc = 0;
  Oscil(const int8_t *d) : t(d) {}
  void setFreq(float f) { inc = (uint32_t)(f * CELLS * 65536.0f / RATE); }
  void setFreq(int f) { setFreq((float)f); }
  void setPhase(uint32_t p) { ph = p << 16; }
  void setTable(const int8_t *d) { t = d; }
  int8_t next() { ph += inc; return t[(ph >> 16) & (CELLS - 1)]; }
};

struct SerialStub { void begin(long) {} template <class T> void print(T) {} template <class T> void println(T) {} } static Serial;
struct TwoWire { void setClock(long) {} } static Wire;

#include "glcdfont.c"
struct Adafruit_SSD1306 {
  uint8_t buf[128 * 64] = {};
  int cx = 0, cy = 0, size = 1, color = 1;
  Adafruit_SSD1306(int, int, TwoWire *, int) {}
  bool begin(int, int) { return true; }
  void clearDisplay() { memset(buf, 0, sizeof buf); }
  void display() { memcpy(g_screen, buf, sizeof buf); }
  void drawPixel(int x, int y, int c) { if (x >= 0 && x < 128 && y >= 0 && y < 64) buf[y * 128 + x] = c; }
  void fillRect(int x, int y, int w, int h, int c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) drawPixel(x + i, y + j, c); }
  void drawFastHLine(int x, int y, int w, int c) { fillRect(x, y, w, 1, c); }
  void drawFastVLine(int x, int y, int h, int c) { fillRect(x, y, 1, h, c); }
  void drawRect(int x, int y, int w, int h, int c) { drawFastHLine(x, y, w, c); drawFastHLine(x, y + h - 1, w, c); drawFastVLine(x, y, h, c); drawFastVLine(x + w - 1, y, h, c); }
  void setTextSize(int s) { size = s; }
  void setTextColor(int c) { color = c; }
  void setCursor(int x, int y) { cx = x; cy = y; }
  void print(char ch) {
    if (ch == '\n') { cx = 0; cy += 8 * size; return; }
    if (cx + 6 * size > 128) { cx = 0; cy += 8 * size; }
    for (int i = 0; i < 5; i++) for (int j = 0; j < 8; j++)
      if (font[(uint8_t)ch * 5 + i] >> j & 1) fillRect(cx + i * size, cy + j * size, size, size, color);
    cx += 6 * size;
  }
  void print(const char *s) { while (*s) print(*s++); }
  template <class T> void print(T v) { print(std::to_string(v).c_str()); }
  template <class T> void println(T v) { print(v); print('\n'); }
};

// Mozzi の EventDelay の代役(時間はシミュレータの音声サンプル数で進む)
struct EventDelay {
  uint32_t dur = 0, begun = 0;
  EventDelay(uint32_t ms = 0) : dur(ms) {}
  void set(uint32_t ms) { dur = ms; }
  void start() { begun = millis(); }
  void start(uint32_t ms) { set(ms); start(); }
  bool ready() { return millis() - begun >= dur; }
};

// mozzi_midi の代役
inline float mtof(float m) { return 440.0f * powf(2.0f, (m - 69.0f) / 12.0f); }

// mozzi_pgmspace の代役(PCではフラッシュとRAMの区別がない)
#define CONSTTABLE_STORAGE(T) const T
#define FLASH_OR_RAM_READ

// Mozzi の ADSR の代役(next() を呼ぶ回数で時間が進む。戻り値は 0〜255)
template <unsigned int CTRL_RATE, unsigned int LERP_RATE> struct ADSR {
  float level = 0, from = 0, lv[4] = {0, 0, 0, 0};
  uint32_t ms[4] = {0, 0, 0, 0}, pos = 0;
  int stage = 4; // 0:A 1:D 2:S 3:R 4:停止
  void setAttackLevel(int v) { lv[0] = v; }
  void setDecayLevel(int v) { lv[1] = v; }
  void setSustainLevel(int v) { lv[2] = v; }
  void setReleaseLevel(int v) { lv[3] = v; }
  void setADLevels(int a, int d) { lv[0] = a; lv[1] = lv[2] = d; lv[3] = 0; }
  void setLevels(int a, int d, int s, int r) { lv[0] = a; lv[1] = d; lv[2] = s; lv[3] = r; }
  void setAttackTime(uint32_t t) { ms[0] = t; }
  void setDecayTime(uint32_t t) { ms[1] = t; }
  void setSustainTime(uint32_t t) { ms[2] = t; }
  void setReleaseTime(uint32_t t) { ms[3] = t; }
  void setTimes(uint32_t a, uint32_t d, uint32_t s, uint32_t r) { ms[0] = a; ms[1] = d; ms[2] = s; ms[3] = r; }
  void noteOn(bool reset = false) { if (reset) level = 0; from = level; pos = 0; stage = 0; }
  void noteOff() { from = level; pos = 0; stage = 3; }
  void update() {}
  bool playing() { return stage < 4; }
  uint8_t next() {
    while (stage < 4) {
      uint32_t len = (uint64_t)ms[stage] * LERP_RATE / 1000;
      if (pos < len) { level = from + (lv[stage] - from) * ++pos / len; break; }
      level = from = lv[stage]; pos = 0; stage++;
    }
    return (uint8_t)level;
  }
};

// Mozzi の ResonantFilter の代役(8bit 版)
enum filter_types { LOWPASS, BANDPASS, HIGHPASS, NOTCH };
template <int TYPE, class SU = uint8_t> struct ResonantFilter {
  int f = 0, q = 0, fb = 0, b0 = 0, b1 = 0;
  void feedback() { fb = q + ((q * (255 - f)) >> 8); }
  void setCutoffFreq(int c) { f = c; feedback(); }
  void setResonance(int r) { q = r; feedback(); }
  void setCutoffFreqAndResonance(int c, int r) { f = c; q = r; feedback(); }
  int next(int in) {
    b0 += ((int64_t)f * ((in - b0) + (((int64_t)fb * (b0 - b1)) >> 8))) >> 8;
    b1 += ((int64_t)f * (b0 - b1)) >> 8;
    return TYPE == LOWPASS ? b1 : TYPE == HIGHPASS ? in - b0 : TYPE == BANDPASS ? b0 - b1 : in - b0 + b1;
  }
};
typedef ResonantFilter<LOWPASS> LowPassFilter;

// Arduino 標準の関数
#include <algorithm>
using std::min;
using std::max;
#define constrain(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
#define PI 3.14159265358979323846
#define bitRead(v, b) (((v) >> (b)) & 1)
inline long random(long n) { return n > 0 ? rand() % n : 0; }
inline long random(long a, long b) { return b > a ? a + rand() % (b - a) : a; }
inline void randomSeed(unsigned long s) { srand(s); }
inline int analogRead(int p) { return g_adc[p]; }
inline void digitalWrite(int, int) {}
