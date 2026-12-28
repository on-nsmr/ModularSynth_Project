#define EXPORT(n) __attribute__((used, export_name(#n)))
extern "C" {
EXPORT(sim_start) void sim_start() {
  for (int i = 0; i < 2048; i++) SIN2048_DATA[i] = (int8_t)lround(127 * sin(i * 6.283185307 / 2048));
  setup();
}
EXPORT(sim_render) float *sim_render(int n) {
  static float out[4096];
  static int c = 0;
  for (int i = 0; i < n; i++, g_samples++) {
    if (g_hold) { g_hold--; out[i] = 0; continue; }
    if (c-- <= 0) { c = MOZZI_AUDIO_RATE / g_crate - 1; updateControl(); }
    out[i] = updateAudio().v / 512.0f;
  }
  loop();
  return out;
}
EXPORT(sim_screen) uint8_t *sim_screen() { return g_screen; }
EXPORT(sim_button) void sim_button(int pin, int d) { g_down[pin] = d; }
EXPORT(sim_knob) void sim_knob(int i, int v) { g_adc[i] = v; }
}
