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
