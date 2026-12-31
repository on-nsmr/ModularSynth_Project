/*
ARPon.ino
esp32c3 mozzi wavetable synth
author: Yasuki Nishimura
date: 2026.8.7
update: 2026.9.22
*/


///// Mozzi Settings /////
#define MOZZI_AUDIO_MODE MOZZI_OUTPUT_PWM  // output mode setting
#define MOZZI_AUDIO_PIN_1 D6  // output pin setting
#define CONTROL_RATE 128  // updateControl()の呼び出し間隔を指定, デフォルトは64
//AUDIO_RATEのデフォルトは 16384 Hz または 32768 Hz


///// libraries /////
#include <Mozzi.h>
#include <Oscil.h>  // oscillator template
#include <ADSR.h>  // envelope
#include <EventDelay.h>
#include <ResonantFilter.h>
#include <mozzi_rand.h>
#include <mozzi_midi.h>

#include <SPI.h>  //for Display
#include <Wire.h>  //for Display
#include <Adafruit_GFX.h>  //for Display
#include <Adafruit_SSD1306.h>  //for Display


///// list of audio sample /////
#include "wavetables2048_int8.h"


///// Pin Settings /////
//Volume Knob = アナログ回路で実装
const int TempoPin = A0;  //Tempo Setting Knob
const int EnvelopePin = A1;  //ADSR Setting Knob
const int PitchPin = A2;  //Pitch Setting Knob
//const int RangePin = D3;  //Range Setting Knob
//Display SDA = D4
//Display SCL = D5
const int OutPin = D6;  //Output pin
const int ScalePin = D7;  //Scale Setting Button
const int NotePin = D8;  //Note Settting Button
const int RangePin = D9;  //Range Setting Button
const int WaveTablePin = D10;  //WaveTable Select Button


///// set genaeral variables /////
int bpm_min = 30;  //最小BPM
int bpm_max = 180;  //最大BPM
int tempo_min = 60000 / bpm_min;  //1拍の時間(ms)
int tempo_max = 60000 / bpm_max;  //1拍の時間(ms)

byte rootNote = 40;      // ルート音（C3など、お好みで）
byte octaveRange = 3;    // 何オクターブ分の範囲でランダムに選ぶか


///// Step Sequencer settings (16分音符ベースのステップシーケンス) /////
const byte STEPS_PER_BAR = 16;   // 4拍 x 4 = 16ステップ/1小節
byte notesPerBar = 8;             // x/16 の x。1小節(16ステップ)のうち何ステップ発音するか（0〜16で指定、あとでノブ等に繋ぐ想定）
bool stepPattern[STEPS_PER_BAR];  // 各ステップで発音するかどうかのフラグ
byte currentStep = 0;             // 現在のステップ位置（0〜15）
EventDelay stepDelay;             // 16分音符1つ分のタイミングを管理

bool lastRangeButtonState = 1;
bool lastNoteButtonState = 1;


///// Scale settings /////
const byte scale_single[] = {0};
const byte scale_yonanuki[] = {0, 2, 4, 7, 9};        // ヨナ抜き長音階（メジャーペンタトニック）
const byte scale_yonanuki_minor[] = {0, 3, 5, 7, 10};  // ヨナ抜き短音階（マイナーペンタトニック）
const byte scale_major[] = {0, 2, 4, 5, 7, 9, 11};     // 通常の長音階
const byte scale_minor[] = {0, 2, 3, 5, 7, 8, 10};     // 通常の短音階

bool lastScaleButtonState = 1;

const char* scaleNames[] = {"01_Single","02_Ynnk+","03_Ynnk-","04_Major","05_Minor"};
const byte* scaleList[] = {scale_single, scale_yonanuki, scale_yonanuki_minor, scale_major, scale_minor};
const byte scaleLengths[] = {1, 5, 5, 7, 7};
const byte scaleListCount = 5;
byte currentScaleIndex = 0;
const byte* currentScale = scaleList[currentScaleIndex];
byte scaleLength = 1;
const char* currentScaleName = scaleNames[currentScaleIndex];


///// WaveTable settings /////
bool lastWaveButtonState = 1;

const char* waveNames[] = {"01_Sin", "02_Saw", "03_Tri", "04_Cos", "05_Cos_02", "06_Env", "07_Squ", "08_Tri_02", "09_Tri_03", "10_Tri_04", "11_Tri_05", "12_Tri_06", "13_test"};
const byte waveTableCount = WTABLES;
byte currentWaveIndex = 0;  // 初期値
const char* currentWaveName = waveNames[currentWaveIndex];  // 初期値


///// initialize Oscillator, Envelope, Delay /////
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> voiceOsc0(STREAM_DATA);  //初期値: Index0(sin波)
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> voiceOsc1(STREAM_DATA);
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> voiceOsc2(STREAM_DATA);
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE> voiceOsc3(STREAM_DATA);

const byte VOICE_COUNT = 4;
Oscil <WTABLE_DIM, MOZZI_AUDIO_RATE>* voiceOsc[VOICE_COUNT] = { &voiceOsc0, &voiceOsc1, &voiceOsc2, &voiceOsc3 };

ADSR <MOZZI_AUDIO_RATE, MOZZI_AUDIO_RATE> voiceEnv[VOICE_COUNT];  //各オシレーターに1つずつ、独立したenvelope

byte currentVoice = 0;  // 現在発音を割り当てているオシレーターの番号（0〜3を順番に巡回）


///// set up and initialize the oled display /////
#define SCREEN_WIDTH 128     // OLED display width, in pixels
#define SCREEN_HEIGHT 64     // OLED display height, in pixels
#define OLED_RESET -1        // Reset pin # (or -1 if sharing Arduino reset pin)
#define SCREEN_ADDRESS 0x3C  ///< See datasheet for Address; 0x3D for 128x64, 0x3C for 128x32
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
unsigned int displayCounter = 0;
const unsigned int DISPLAY_UPDATE_INTERVAL = 32; // 128Hz / 30 = 4回/秒 更新



void setup() {
  Serial.begin(115200);
  // pin mode settings
  pinMode(OutPin, OUTPUT);
  pinMode(WaveTablePin, INPUT_PULLUP);
  pinMode(ScalePin, INPUT_PULLUP);
  pinMode(RangePin, INPUT_PULLUP);
  pinMode(NotePin, INPUT_PULLUP);

  // Mozzi settings
  randSeed();
  for (byte i = 0; i < VOICE_COUNT; i++) {
    voiceEnv[i].setADLevels(255, 255);
  }
  stepDelay.set(500);
  generateStepPattern(notesPerBar);  // 最初のステップパターンを生成
  startMozzi(CONTROL_RATE);

  //initial display
  display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS);
  Wire.setClock(400000);  // 描画時間を短くしてオーディオへの影響を減らす
  InitialDisplay();
}


void updateControl(){
  // read digital inputs
  bool wave_value = digitalRead(WaveTablePin);
  bool scale_value = digitalRead(ScalePin);
  bool range_value = digitalRead(RangePin);
  bool note_value = digitalRead(NotePin);

  // read analog inputs
  int tempo_value = mozziAnalogRead<10>(TempoPin);
  int currentBpm = map(tempo_value, 0, 1023, bpm_min, bpm_max);
  int tempo = 60000 / currentBpm;  // 1拍（4分音符）の時間(ms)
  int stepTime = tempo / 4;  // 1ステップ（16分音符）の時間(ms) = 4拍x4 = 16ステップ/小節
  int env_value = mozziAnalogRead<10>(EnvelopePin);
  float env = env_value / 1023.0;
  int pitch_value = mozziAnalogRead<10>(PitchPin);
  int pitch = 30 + (pitch_value / 30);  //30~64
  //Serial.print("range_value: ");
  //Serial.println(range_value);

  // WaveTabeの変更
  if (wave_value == 0 && lastWaveButtonState == 1) {
    currentWaveIndex = (currentWaveIndex + 1) % waveTableCount;
    for (byte i = 0; i < VOICE_COUNT; i++) {
      voiceOsc[i]->setTable(STREAM_DATA + currentWaveIndex * WTABLE_DIM);
    }
    currentWaveName = waveNames[currentWaveIndex];
  }
  lastWaveButtonState = wave_value;
  
  // Envelopeの変更
  float curve = 2.5;  // 1.0なら線形、大きくするほどメリハリが強調される, 1~4目安
  int attackTime = (int)(tempo * pow(env, curve));  // Attack: env^curveでカーブをつける。curveを大きくするほど低い値での変化が緩やかになり、高い値で急激に伸びる（＝リバース感が強く出る）
  int decayTime = 20;  // Decay: ごく短く固定でOK（levelが同じなので実質音量には影響しない）
  int releaseTime = (int)(tempo * 0.3 * pow(1 - env, 2));  // release: 高envでほぼ0に近づけて、ピーク直後にスパッと切れるようにする
  for (byte i = 0; i < VOICE_COUNT; i++) {
    voiceEnv[i].setTimes(attackTime, decayTime, 0, releaseTime);  // 4ボイスすべて同じenvelope時間に揃える
  }
  //envelope.setTimes(attackTime, decayTime, 0, releaseTime);  // adjust envelope times
  //envelope_code.setTimes(attackTime*4, decayTime*4, 0, releaseTime*4);
  
  // Scaleの変更
  if (scale_value == 0 && lastScaleButtonState == 1) {
    currentScaleIndex = (currentScaleIndex + 1) % scaleListCount;
    currentScale = scaleList[currentScaleIndex];
    scaleLength = scaleLengths[currentScaleIndex];
    currentScaleName = scaleNames[currentScaleIndex];
  }
  lastScaleButtonState = scale_value;

  // pitchの変更
  rootNote = pitch;

  // rangeの変更
  if (range_value == 0 && lastRangeButtonState == 1) {
    octaveRange = (octaveRange + 1) % 5;
  }
  lastRangeButtonState = range_value;

  // note数の変更
  if (note_value == 0 && lastNoteButtonState == 1) {
    notesPerBar = (notesPerBar + 1) % 16;
  }
  lastNoteButtonState = note_value;

  
  // 周波数の設定、ノート（16ステップのうち、stepPatternでtrueになっているステップだけ発音）
  // 発音するたびに、4つのオシレーター(voiceOsc[0]〜[3])を順番に1つずつ使う（ラウンドロビン）
  if (stepDelay.ready()) {
    if (stepPattern[currentStep]) {
      currentVoice = (currentVoice + 1) % VOICE_COUNT;  // 次のオシレーターに順番を送る
      voiceEnv[currentVoice].noteOn(true);

      // スケール内からランダムに音を選ぶ
      byte degree = rand(scaleLength);  // スケール内の音の番号をランダムに選ぶ
      byte octave = rand(octaveRange);  // オクターブもランダムに選ぶ
      byte midi_note = rootNote + currentScale[degree] + (octave * 12);

      voiceOsc[currentVoice]->setFreq((int)mtof(midi_note));  //MIDIノート番号 → 周波数（Hz）に変換して、値を設定
    }

    currentStep++;
    if (currentStep >= STEPS_PER_BAR) {
      currentStep = 0;
      generateStepPattern(notesPerBar+1);  // 1小節終わったら次の16ステップ分の発音パターンを再抽選
    }

    stepDelay.start(stepTime);
  }

  displayCounter++;
  if (displayCounter >= DISPLAY_UPDATE_INTERVAL) {
    displayCounter = 0;
    DisplayValue(currentScaleName, currentWaveName, currentBpm, env_value, rootNote, octaveRange+1, notesPerBar+1);
  }
}


AudioOutput updateAudio(){
  int mixed = 0;  // 4つのオシレーター(voiceOsc[0]〜[3])それぞれに独立したenvelope(voiceEnv[0]〜[3])をかけて合算する
  for (byte i = 0; i < VOICE_COUNT; i++) {
    voiceEnv[i].update();
    // 掛け算した後、8ビット分シフトして正規化（envelopeは0-255なので256で割るのと同じ）
    mixed += (voiceEnv[i].next() * voiceOsc[i]->next()) >> 8;
  }
  return MonoOutput::fromNBit(10, mixed).clip();
}


void loop() {
  audioHook();  // required here
}



///////////////////////////////////////////////////////////////
////////////////////////FUNCTIONS//////////////////////////////
///////////////////////////////////////////////////////////////


void generateStepPattern(byte numNotes) {
  numNotes = constrain(numNotes, 0, STEPS_PER_BAR);

  for (byte i = 0; i < STEPS_PER_BAR; i++) {
    stepPattern[i] = false;
  }

  byte placed = 0;
  while (placed < numNotes) {
    byte idx = rand(STEPS_PER_BAR);
    if (!stepPattern[idx]) {
      stepPattern[idx] = true;
      placed++;
    }
  }
}

///////////////////////////////////////////////////////////////

void InitialDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(36, 14);
  display.print("Module_01");
  display.setCursor(48, 28);
  display.print("ARPon");
  display.setCursor(15, 48);
  display.print("Yasuki Nishimura");

  display.display();
  delay(4000);
}

///////////////////////////////////////////////////////////////

void DisplayValue(const char* currentScaleName, const char* currentWaveName, int currentBpm, int env_value, int rootNote, int range, int note) {
  int bpm_pix = 42 * currentBpm / bpm_max;
  int envelope_pix = 42 * env_value / 1023;
  int root_pix = (42 * (rootNote-30)) / (64-30);
  
  display.clearDisplay();
  display.setTextSize(1);  // Normal 1:1 pixel scale
  display.setTextColor(WHITE);  // Draw white text

  display.setCursor(3, 8);    // Start at a specific point
  display.print("bpm:");
  display.print(currentBpm);
  display.setCursor(3, 24);    // Start at a specific point
  display.print("A env R");
  display.setCursor(3, 40);    // Start at a specific point
  display.print("root:");
  display.print(rootNote);
  
  display.drawRect(3, 17, 42, 6, WHITE);  //四角（塗りなし）
  display.fillRect(3, 17, bpm_pix, 6, WHITE);  //四角（塗りつぶし）
  display.drawRect(3, 33, 42, 6, WHITE);  //四角（塗りなし）
  display.fillRect(3, 33, envelope_pix, 6, WHITE);  //四角（塗りつぶし）
  display.drawRect(3, 49, 42, 6, WHITE);  //四角（塗りなし）
  display.fillRect(3, 49, root_pix, 6, WHITE);  //四角（塗りつぶし）

  display.drawFastVLine(48, 4, 56, WHITE);  //線（指定座標から垂線）,(x, y, 長さ, 色)

  display.setCursor(51, 0);    // Start at a specific point
  display.print("wave:");
  display.setCursor(51, 8);    // Start at a specific point
  display.print(currentWaveName);
  display.setCursor(51, 16);    // Start at a specific point
  display.print("range:");
  display.setCursor(51, 24);    // Start at a specific point
  display.print(range);
  display.print(" / 5");
  display.setCursor(51, 32);    // Start at a specific point
  display.print("note:");
  display.setCursor(51, 40);    // Start at a specific point
  display.print(note);
  display.print(" / 16");
  display.setCursor(51, 48);    // Start at a specific point
  display.print("scale:");
  display.setCursor(51, 56);    // Start at a specific point
  display.print(currentScaleName);


  display.display();
}
