// ブラウザ内の Clang でコンパイルする(画面や音を止めないよう Worker で実行)
import { runClang } from 'https://cdn.jsdelivr.net/npm/@yowasp/clang@22.0.0-git20695-13/gen/bundle.js';
const HEADERS = ['ADSR.h', 'ResonantFilter.h', 'mozzi_pgmspace.h', 'Arduino.h', 'Mozzi.h', 'EventDelay.h', 'mozzi_midi.h', 'Oscil.h', 'mozzi_rand.h', 'SPI.h', 'Wire.h', 'Adafruit_GFX.h', 'Adafruit_SSD1306.h'];
const FONT = 'https://cdn.jsdelivr.net/gh/adafruit/Adafruit-GFX-Library@1.11.9/glcdfont.c';
const FUNC = /^((?:static\s+)?(?:inline\s+)?(?:void|int|bool|byte|float|long|char|uint\d+_t|AudioOutput)\s+\w+\s*\([^;{)]*\))\s*\{/gm;
const get = async u => { const r = await fetch(u, { cache: 'no-store' }); if (!r.ok) throw new Error(u + ' を読み込めません'); return r.text(); };
let base;

// Arduino と同じように関数の宣言を自動で足す
function withPrototypes(code, name) {
  const found = [...code.matchAll(FUNC)];
  if (!found.length) return code;
  const at = found[0].index, line = code.slice(0, at).split('\n').length;
  return code.slice(0, at) + found.map(m => m[1] + ';\n').join('') + `#line ${line} "${name}"\n` + code.slice(at);
}

onmessage = async ({ data: { code, name } }) => {
  name = name.replace(/["\\\r\n]/g, '_');
  let log = '';
  const text = new TextDecoder();
  const out = b => { if (b) log += text.decode(b, { stream: true }); };
  try {
    if (!base) {
      const [sim, runtime, font] = await Promise.all(['sim.h', 'runtime.h', FONT].map(get));
      const stub = '#include "sim.h"\n';
      base = { 'sim.h': sim, 'runtime.h': runtime, 'glcdfont.c': font,
        tables: { 'sin2048_int8.h': '#include "../sim.h"\n' },
        ...Object.fromEntries(HEADERS.map(h => [h, stub])) };
    }
    // #include "..." の自作ヘッダは、index.html と同じフォルダから読み込む
    const local = {};
    for (const [, name] of code.matchAll(/^\s*#include\s+"([\w-]+\.h)"/gm)) {
      if (name in base) continue;
      const r = await fetch(name, { cache: 'no-store' });
      if (!r.ok) throw new Error(name + ' がありません。index.html と同じフォルダにアップロードしてください。');
      local[name] = await r.text();
    }
    const src = `#include "sim.h"\n#line 1 "${name}"\n${withPrototypes(code, name)}\n#include "runtime.h"\n`;
    const files = await runClang(['clang++', '--target=wasm32-wasip1', '-O2', '-fno-exceptions', '-Wno-c++11-narrowing',
      '-mexec-model=reactor', '-I.', 'sketch.cpp', '-o', 'sim.wasm'],
      { ...base, ...local, 'sketch.cpp': src }, { stdout: out, stderr: out });
    postMessage({ wasm: files['sim.wasm'], log });
  } catch (e) {
    postMessage({ log: log || String(e) });
  }
};
