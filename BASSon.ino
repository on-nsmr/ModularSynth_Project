/*
bass_drone.ino
esp32c3 mozzi bass drone synth
base: synth_proto.ino by Yasuki Nishimura

[Knobs]
A0 : AUTO -> Tempo (BPM) / MANUAL -> グライド時間 (設定値はAUTOでも保持)
A1 : Drive
A2 : Root note (C1〜B2)

[Buttons]
D7  : Scale select
D8  : AUTO  -> 音程切替の頻度 (1,2,4,8,16,32拍ごと)
      MANUAL-> 押すと音程が切り替わる
D9  : Mode (AUTO / MANUAL)
D10 : WaveTable select
*/

///// Mozzi Settings /////
#define MOZZI_AUDIO_MODE MOZZI_OUTPUT_PWM
#define MOZZI_AUDIO_PIN_1 D6
#define CONTROL_RATE 128

///// Libraries /////
#include <Mozzi.h>
#include <Oscil.h>
#include <EventDelay.h>
#include <mozzi_rand.h>
#include <mozzi_midi.h>

#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#include "wavetables2048_int8.h"

///// Pins /////
const int TempoPin = A0;
const int DrivePin = A1;
const int RootPin  = A2;
const int OutPin   = D6;
const int ScalePin = D7;
const int ChangePin = D8;  // AUTO: 切替頻度 / MANUAL: 音程切替
const int ModePin  = D9;
const int WaveTablePin = D10;

///// General /////
const int bpm_min = 30;
const int bpm_max = 180;

const byte OCTAVE_RANGE = 2;  // ルートから何オクターブ分の範囲で選ぶか

///// Mode /////
const byte MODE_AUTO = 0;
const byte MODE_MANUAL = 1;
byte currentMode = MODE_AUTO;
const char* modeNames[] = {"AUTO", "MANUAL"};

///// Pitch change interval (AUTO) /////
const byte intervalBeats[] = {1, 2, 4, 8, 16, 32};
const byte intervalCount = 6;
byte intervalIndex = 2;  // 初期値: 4拍ごと
byte beatCount = 0;
EventDelay beatDelay;

///// Scale /////
const byte scale_single[] = {0};
const byte scale_yonanuki[] = {0, 2, 4, 7, 9};
const byte scale_yonanuki_minor[] = {0, 3, 5, 7, 10};
const byte scale_major[] = {0, 2, 4, 5, 7, 9, 11};
const byte scale_minor[] = {0, 2, 3, 5, 7, 8, 10};

const char* scaleNames[] = {"01_Single", "02_Ynnk+", "03_Ynnk-", "04_Major", "05_Minor"};
const byte* scaleList[] = {scale_single, scale_yonanuki, scale_yonanuki_minor, scale_major, scale_minor};
const byte scaleLengths[] = {1, 5, 5, 7, 7};
const byte scaleListCount = 5;
byte currentScaleIndex = 0;
const byte* currentScale = scaleList[0];
byte scaleLength = 1;
const char* currentScaleName = scaleNames[0];

///// Wave /////
const char* waveNames[] = {"01_Sin", "02_Saw", "03_Tri", "04_Cos", "05_Cos_02", "06_Env", "07_Squ", "08_Tri_02", "09_Tri_03", "10_Tri_04", "11_Tri_05", "12_Tri_06", "13_test"};
const byte waveTableCount = WTABLES;
byte currentWaveIndex = 0;
const char* currentWaveName = waveNames[0];

///// Button states /////
bool lastWaveButtonState = 1;
bool lastScaleButtonState = 1;
bool lastChangeButtonState = 1;
bool lastModeButtonState = 1;

///// Oscillators (drone) /////
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> oscMain(STREAM_DATA);  // メイン
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> oscSub(STREAM_DATA);   // 1オクターブ下(常にSin)
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> oscDetune(STREAM_DATA); // わずかにデチューン(厚み)

const float DETUNE_RATIO = 1.0002f;

///// Pitch state /////
byte rootNote = 30;
byte targetDegree = 0;   // スケール内の音の番号
byte targetOctave = 0;
float noteSmooth = 30.0f;  // グライド用の現在ノート(MIDI番号, 小数)
int glideMs = 150;         // グライド時間(ms)。MANUALで設定した値をAUTOでも保持

///// Drive (audio側で使う) /////
volatile int driveGain = 256;  // 256 = x1.0

///// Display /////
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x3C
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
unsigned int displayCounter = 0;
const unsigned int DISPLAY_UPDATE_INTERVAL = 30;


void setup() {
  Serial.begin(115200);
  pinMode(OutPin, OUTPUT);
  pinMode(WaveTablePin, INPUT_PULLUP);
  pinMode(ScalePin, INPUT_PULLUP);
  pinMode(ChangePin, INPUT_PULLUP);
  pinMode(ModePin, INPUT_PULLUP);

  randSeed();

  oscSub.setTable(STREAM_DATA);  // sin
  pickNewNote();
  beatDelay.set(500);

  startMozzi(CONTROL_RATE);

  display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS);
  InitialDisplay();
}


void updateControl() {
  // ---- digital inputs ----
  bool wave_value   = digitalRead(WaveTablePin);
  bool scale_value  = digitalRead(ScalePin);
  bool change_value = digitalRead(ChangePin);
  bool mode_value   = digitalRead(ModePin);

  // ---- analog inputs ----
  int tempo_value = mozziAnalogRead<10>(TempoPin);
  int drive_value = mozziAnalogRead<10>(DrivePin);
  int root_value  = mozziAnalogRead<10>(RootPin);

  int bpm = map(tempo_value, 0, 1023, bpm_min, bpm_max);
  int beatTime = 60000 / bpm;  // 1拍(ms)

  // Drive: x1.0 〜 x約10
  driveGain = 256 + (int)((drive_value * 2300L) >> 10);

  // Root: 24(C1) 〜 47(B2)
  rootNote = 24 + (root_value * 24) / 1024;

  // ---- Wave ----
  if (wave_value == 0 && lastWaveButtonState == 1) {
    currentWaveIndex = (currentWaveIndex + 1) % waveTableCount;
    oscMain.setTable(STREAM_DATA + currentWaveIndex * WTABLE_DIM);
    oscDetune.setTable(STREAM_DATA + currentWaveIndex * WTABLE_DIM);
    currentWaveName = waveNames[currentWaveIndex];
  }
  lastWaveButtonState = wave_value;

  // ---- Scale ----
  if (scale_value == 0 && lastScaleButtonState == 1) {
    currentScaleIndex = (currentScaleIndex + 1) % scaleListCount;
    currentScale = scaleList[currentScaleIndex];
    scaleLength = scaleLengths[currentScaleIndex];
    currentScaleName = scaleNames[currentScaleIndex];
    targetDegree = targetDegree % scaleLength;  // 範囲外にならないよう補正
  }
  lastScaleButtonState = scale_value;

  // ---- Mode ----
  if (mode_value == 0 && lastModeButtonState == 1) {
    currentMode = (currentMode == MODE_AUTO) ? MODE_MANUAL : MODE_AUTO;
    beatCount = 0;
  }
  lastModeButtonState = mode_value;

  // ---- Change button ----
  bool changePressed = (change_value == 0 && lastChangeButtonState == 1);
  lastChangeButtonState = change_value;

  // ---- グライド時間 ----
  // MANUALモードのときだけノブで更新し、その値をAUTOでも使い続ける
  if (currentMode == MODE_MANUAL) {
    glideMs = map(tempo_value, 0, 1023, 5, 1000);
  }
  float glideTicks = glideMs * CONTROL_RATE / 1000.0f;
  float coef = 1.0f / (glideTicks + 1.0f);

  // ---- 音程切替 ----
  if (currentMode == MODE_AUTO) {
    if (changePressed) {
      intervalIndex = (intervalIndex + 1) % intervalCount;
      beatCount = 0;
    }
    if (beatDelay.ready()) {
      beatCount++;
      if (beatCount >= intervalBeats[intervalIndex]) {
        beatCount = 0;
        pickNewNote();
      }
      beatDelay.start(beatTime);
    }
  } else {
    if (changePressed) {
      pickNewNote();
    }
  }

  // ---- ピッチ更新(ルートノブはリアルタイムに反映) ----
  float targetNote = rootNote + currentScale[targetDegree] + targetOctave * 12;
  noteSmooth += (targetNote - noteSmooth) * coef;

  float freq = mtof(noteSmooth);
  oscMain.setFreq(freq);
  oscDetune.setFreq(freq * DETUNE_RATIO);
  oscSub.setFreq(freq * 0.5f);

  // ---- Display ----
  displayCounter++;
  if (displayCounter >= DISPLAY_UPDATE_INTERVAL) {
    displayCounter = 0;
    DisplayValue(bpm, drive_value, rootNote);
  }
}


AudioOutput updateAudio() {
  int sig = oscMain.next() + oscSub.next() + oscDetune.next();  // 約 ±384

  // Drive: ゲインをかけてソフトクリップ  y = x / (1 + |x|/512)
  long x = ((long)sig * driveGain) >> 8;
  long ax = x < 0 ? -x : x;
  int y = (int)((x * 512) / (512 + ax));

  return MonoOutput::fromNBit(10, y).clip();
}


void loop() {
  audioHook();
}


///////////////////////////////////////////////////////////////
////////////////////////FUNCTIONS//////////////////////////////
///////////////////////////////////////////////////////////////

void pickNewNote() {
  targetDegree = rand(scaleLength);
  targetOctave = rand(OCTAVE_RANGE);
}

///////////////////////////////////////////////////////////////

void InitialDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(36, 14);
  display.print("Module_02");
  display.setCursor(39, 28);
  display.print("BASS DRONE");
  display.setCursor(15, 48);
  display.print("Yasuki Nishimura");
  display.display();
  delay(4000);
}

///////////////////////////////////////////////////////////////

void DisplayValue(int bpm, int drive_value, int root) {
  int bpm_pix = 42 * bpm / bpm_max;
  int drive_pix = 42 * drive_value / 1023;
  int root_pix = (42 * (root - 24)) / 23;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);

  display.setCursor(3, 8);
  display.print("bpm:");
  display.print(bpm);
  display.setCursor(3, 24);
  display.print("drive");
  display.setCursor(3, 40);
  display.print("root:");
  display.print(root);

  display.drawRect(3, 17, 42, 6, WHITE);
  display.fillRect(3, 17, bpm_pix, 6, WHITE);
  display.drawRect(3, 33, 42, 6, WHITE);
  display.fillRect(3, 33, drive_pix, 6, WHITE);
  display.drawRect(3, 49, 42, 6, WHITE);
  display.fillRect(3, 49, root_pix, 6, WHITE);

  display.drawFastVLine(48, 4, 56, WHITE);

  display.setCursor(51, 0);
  display.print("mode:");
  display.print(modeNames[currentMode]);
  display.setCursor(51, 16);
  display.print("wave:");
  display.setCursor(51, 24);
  display.print(currentWaveName);
  display.setCursor(51, 32);
  display.print("chg:");
  if (currentMode == MODE_AUTO) {
    display.print(intervalBeats[intervalIndex]);
    display.print(" beat");
  } else {
    display.print("push");
  }
  display.setCursor(51, 48);
  display.print("scale:");
  display.setCursor(51, 56);
  display.print(currentScaleName);

  display.display();
}
