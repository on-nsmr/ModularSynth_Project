/*
DRUMon.ino
esp32c3 mozzi drum machine (Kick / Snare / HiHat / Rimshot)
author: Yasuki Nishimura
date: 2026.11.1
update: 2026.11.1

[ボタン]
 D7  VOICE  : 設定対象の音色を切り替え (KICK > SNARE > HAT > RIM)
 D8  PATTERN: 短押し=リズムパターン変更 / 長押し=選択中の音色をミュート
 D9  DENSITY: 発音頻度(パターンの各ヒットが鳴る確率)を変更
 D10 FN     : ファンクション (押しながらノブを回す)

[ノブ]
 A0 TEMPO   : テンポ        / FN+ → シャッフル(スウィング)の強さ
 A1 DRIVE   : ドライブ      / FN+ → ピッチ (どちらも選択中の音色のみ)
 A2 RANDOM  : 右に回すほどパターン外のトリガーが増える。
              半分より右でフィルイン(小節終わりにスネア等が増える)

[ノブのピックアップ]
 FNの切り替えや音色の切り替えをした直後は、ノブの位置と保存値がズレているので
 ノブを保存値に近づけるまで値は変わりません (画面の * が「まだ追いついていない」印)。
*/


///// Mozzi Settings /////
#define MOZZI_AUDIO_MODE MOZZI_OUTPUT_PWM  // output mode setting
#define MOZZI_AUDIO_PIN_1 D6               // output pin setting
#define CONTROL_RATE 256                   // ドラムはタイミングが大事なので高めに(シンセは128)
//AUDIO_RATEのデフォルトは 16384 Hz または 32768 Hz


///// libraries /////
#include <Mozzi.h>
#include <Oscil.h>
#include <tables/sin2048_int8.h>
#include <mozzi_rand.h>

#include <SPI.h>  //for Display
#include <Wire.h>  //for Display
#include <Adafruit_GFX.h>  //for Display
#include <Adafruit_SSD1306.h>  //for Display


///// Pin Settings /////
//Volume Knob = アナログ回路で実装
const int TempoPin = A0;  // Tempo / (FN) Shuffle
const int DrivePin = A1;  // Drive / (FN) Pitch
const int RandPin = A2;   // Random trigger / fill-in
//const int RangePin = D3;  // Range Setting Knob
//Display SDA = D4
//Display SCL = D5
const int OutPin = D6;  // Output pin
const int VoicePin = D7;  // Setting Target Change Button
//const int NotePin = D8;  // Note Setting Button
const int PatternPin = D9;  // Pattern Setting Button
const int FnPin = D10;  // Function Button


///// Voices /////
const byte V_KICK = 0, V_SNARE = 1, V_HAT = 2, V_RIM = 3;
const byte VOICE_COUNT = 4;
const char* voiceNames[] = {"KICK", "SNARE", "HAT", "RIM"};
const char voiceChars[] = {'K', 'S', 'H', 'R'};


///// Note Pattern (16step) /////
const byte STEPS_PER_BAR = 16;  // 1小節のステップ数
const byte NUM_PAT = 8;  // 各パートのパターン数
const uint16_t patterns[VOICE_COUNT][NUM_PAT] = {
  // KICK
  { 0b1000000010000000, 0b1000100010001000, 0b1000000000100000, 0b1001001010010010,
    0b1000000110100000, 0b1010000010100000, 0b1000100000101000, 0b1000101010001010 },
  // SNARE
  { 0b0000100000001000, 0b0000100000001001, 0b0000100000001000, 0b0000100000101000,
    0b0000100100001010, 0b0000100000001100, 0b0001000001001000, 0b0000101000001000 },
  // HAT
  { 0b1010101010101010, 0b1111111111111111, 0b0010001000100010, 0b1011101110111011,
    0b1000100010001000, 0b1110111011101110, 0b0100010001000100, 0b1010101110101011 },
  // RIM
  { 0b0000001000000010, 0b0001001000010010, 0b0010010000100100, 0b0000000000000100,
    0b0100000001000000, 0b0000001000000000, 0b0100100001001000, 0b0000000100000100 }
};

// 発音頻度: パターン上のヒットが実際に鳴る確率(%)
//const byte DENS_LEVELS = 5;
//const byte densPct[DENS_LEVELS] = {100, 80, 60, 40, 20};

// ランダム: パターン外ステップに足されるトリガー確率の最大値(%) / フィル時の最大加算(%)
const byte extraW[VOICE_COUNT] = {30, 45, 70, 60};
const byte fillW[VOICE_COUNT] = {40, 90, 20, 50};


///// set genaeral variables /////
byte selVoice = 0;
byte patIdx[VOICE_COUNT] = {0, 0, 0, 0};
//byte densLevel[VOICE_COUNT] = {0, 0, 0, 0};
bool muted[VOICE_COUNT] = {false, false, false, false};
int driveVal[VOICE_COUNT] = {0, 0, 0, 0};            // 0〜1023
int pitchVal[VOICE_COUNT] = {512, 512, 512, 512};    // 0〜1023
int tempo_value = 512;
int shuffle_value = 0;
int rand_value = 0;

// ノブのピックアップ(追いつくまで値を変えない)
bool tempoLocked = false, shuffleLocked = true, driveLocked = true, pitchLocked = true;
const int PICKUP = 40;

const int bpm_min = 30;
const int bpm_max = 180;

byte currentStep = 0;  // 現在のステップ位置（0〜15）
byte lastStep = 0;     // 表示用: 直前に鳴らしたステップ
byte barCount = 0;     // 0〜3 (4小節で1周、4小節目をフィル小節にする)
uint32_t nextStepUs = 0;  // 次のステップの時刻
int currentBpm = 120;


///// Button Settings /////
struct Btn {
  byte pin;        // 接続ピン番号
  bool state;      // true = 押されている
  byte cnt;
  bool pressed;    // このtickで押された
  bool released;   // このtickで離された
  uint32_t downAt; // 押された時刻(ms)
};
Btn btnVoice = {VoicePin, false, 0, false, false, 0};
Btn btnPat = {PatternPin, false, 0, false, false, 0};
//Btn btnDens = {NotePin, false, 0, false, false, 0};
Btn btnFn = {FnPin, false, 0, false, false, 0};
bool patLongDone = false;  //長押し判定
const uint32_t LONG_PRESS_MS = 600;  //長押し閾値

void btnUpdate(Btn &b, uint32_t nowMs) {
  b.pressed = false;
  b.released = false;
  bool raw = (digitalRead(b.pin) == LOW);
  if (raw != b.state) {
    if (++b.cnt >= 3) {  // 3tick(約12ms)同じ状態が続いたら確定
      b.state = raw;
      b.cnt = 0;
      if (raw) { b.pressed = true; b.downAt = nowMs; }
      else b.released = true;
    }
  } else {
    b.cnt = 0;
  }
}


///// 音源 /////
#define SRS ((MOZZI_AUDIO_RATE >= 32768) ? 1 : 0)  // サンプリングレートが2倍ならdecayも1段ずらして時間を揃える
const byte DK_KICK = 12 + SRS;
const byte DK_SN_T = 10 + SRS;
const byte DK_SN_N = 11 + SRS;
const byte DK_HAT = 9 + SRS;
const byte DK_RIM = 8 + SRS;
const byte PMASK = (MOZZI_AUDIO_RATE >= 32768) ? 31 : 15;

const uint32_t ENV_MAX = 0xFFFFFF;
uint32_t envKick = 0, envSnT = 0, envSnN = 0, envHat = 0, envRim = 0;
uint32_t kickPE = 0;  // キックのピッチエンベロープ
uint32_t noiseState = 12345;
int hatLp = 0;

Oscil<SIN2048_NUM_CELLS, MOZZI_AUDIO_RATE> kickOsc(SIN2048_DATA);
Oscil<SIN2048_NUM_CELLS, MOZZI_AUDIO_RATE> snareOsc(SIN2048_DATA);
Oscil<SIN2048_NUM_CELLS, MOZZI_AUDIO_RATE> rimOsc(SIN2048_DATA);

int kickBase = 50;
int hatCoef = 100;
int driveGain[VOICE_COUNT] = {16, 16, 16, 16};  // Q4 (16 = 等倍)


///// set up and initialize the oled display /////
#define SCREEN_WIDTH 128     // OLED display width, in pixels
#define SCREEN_HEIGHT 64     // OLED display height, in pixels
#define OLED_RESET -1        // Reset pin # (or -1 if sharing Arduino reset pin)
#define SCREEN_ADDRESS 0x3C  ///< See datasheet for Address; 0x3D for 128x64, 0x3C for 128x32
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
unsigned int displayCounter = 0;
const unsigned int DISPLAY_UPDATE_INTERVAL = 64;  // 256Hz / 64 = 4回/秒 更新



void setup() {
  Serial.begin(115200);
  // pin mode settings
  pinMode(OutPin, OUTPUT);
  pinMode(VoicePin, INPUT_PULLUP);
  pinMode(PatternPin, INPUT_PULLUP);
  //pinMode(NotePin, INPUT_PULLUP);
  pinMode(FnPin, INPUT_PULLUP);

  // Mozzi settings
  randSeed();
  tempo_value = mozziAnalogRead<10>(TempoPin);  // 起動時はテンポだけノブの位置をそのまま採用
  startMozzi(CONTROL_RATE);
  nextStepUs = mozziMicros() + 100000;

  //initial display
  display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS);
  Wire.setClock(400000);  // 描画時間を短くしてオーディオへの影響を減らす
  InitialDisplay();
}


void updateControl() {
  uint32_t nowMs = millis();
  // read digital inputs
  btnUpdate(btnVoice, nowMs);
  btnUpdate(btnPat, nowMs);
  //btnUpdate(btnDens, nowMs);
  btnUpdate(btnFn, nowMs);
  bool fn = btnFn.state;

  // --- ボタン処理 ---
  if (btnFn.pressed || btnFn.released) onContextChange(fn);

  if (btnVoice.pressed) {
    selVoice = (selVoice + 1) % VOICE_COUNT;
    onContextChange(fn);
  }

  // PATTERN: 短押し=パターン変更, 長押し=ミュート切替
  if (btnPat.pressed) patLongDone = false;
  if (btnPat.state && !patLongDone && (nowMs - btnPat.downAt) >= LONG_PRESS_MS) {
    muted[selVoice] = !muted[selVoice];
    patLongDone = true;
  }
  if (btnPat.released && !patLongDone) {
    patIdx[selVoice] = (patIdx[selVoice] + 1) % NUM_PAT;
  }

  //if (btnDens.pressed) {
    //densLevel[selVoice] = (densLevel[selVoice] + 1) % DENS_LEVELS;
  //}

  // --- ノブ処理 ---
  int a0 = mozziAnalogRead<10>(TempoPin);
  int a1 = mozziAnalogRead<10>(DrivePin);
  int a2 = mozziAnalogRead<10>(RandPin);

  if (!fn) knobPickup(a0, tempo_value, tempoLocked);
  else knobPickup(a0, shuffle_value, shuffleLocked);

  if (!fn) knobPickup(a1, driveVal[selVoice], driveLocked);
  else knobPickup(a1, pitchVal[selVoice], pitchLocked);

  rand_value = a2;

  // --- 値の反映 ---
  currentBpm = map(tempo_value, 0, 1023, bpm_min, bpm_max);
  uint32_t base16 = 15000000UL / currentBpm;               // 16分音符1つ分(us)
  byte swing = (shuffle_value * 33L) / 1023;              // 0〜33 (%)

  for (byte v = 0; v < VOICE_COUNT; v++) {
    driveGain[v] = 16 + ((driveVal[v] * 240L) >> 10);  // 1倍〜16倍
  }
  kickBase = 35 + ((pitchVal[V_KICK] * 55L) >> 10);                  // 35〜90Hz
  snareOsc.setFreq((int)(130 + ((pitchVal[V_SNARE] * 190L) >> 10))); // 130〜320Hz
  hatCoef = 40 + ((pitchVal[V_HAT] * 180L) >> 10);                   // ハイパス強さ(大きいほど高域のみ)
  rimOsc.setFreq((int)(700 + ((pitchVal[V_RIM] * 2100L) >> 10)));    // 700〜2800Hz

  // --- ステップシーケンサ (mozziMicros基準でズレを溜めない) ---
  uint32_t now = mozziMicros();
  if ((int32_t)(now - nextStepUs) >= 0) {
    // 偶数ステップの後は長め、奇数ステップの後は短めにして裏拍を遅らせる(シャッフル)
    uint32_t interval = (currentStep & 1) ? (base16 * (100 - swing) / 100)
                                          : (base16 * (100 + swing) / 100);
    playStep();
    lastStep = currentStep;
    currentStep++;
    if (currentStep >= STEPS_PER_BAR) {
      currentStep = 0;
      barCount = (barCount + 1) & 3;
    }
    nextStepUs += interval;
    if ((int32_t)(now - nextStepUs) > 0) nextStepUs = now + interval;  // 大きく遅れたら追いつき直す
  }

  // --- 表示 ---
  displayCounter++;
  if (displayCounter >= DISPLAY_UPDATE_INTERVAL) {
    displayCounter = 0;
    DisplayValue(fn);
  }
}


AudioOutput updateAudio() {
  // ノイズ(線形合同法)
  noiseState = noiseState * 1664525UL + 1013904223UL;
  int n1 = (int8_t)(noiseState >> 24);
  int n2 = (int8_t)(noiseState >> 16);

  // 各エンベロープを指数減衰
  envKick -= envKick >> DK_KICK;
  envSnT -= envSnT >> DK_SN_T;
  envSnN -= envSnN >> DK_SN_N;
  envHat -= envHat >> DK_HAT;
  envRim -= envRim >> DK_RIM;

  // キック: ピッチが素早く下がるサイン波
  static byte tick = 0;
  if ((++tick & PMASK) == 0) {
    kickPE -= kickPE >> 4;
    kickOsc.setFreq(kickBase + (int)((kickPE * 140UL) >> 16));
  }
  int kick = (kickOsc.next() * (int)(envKick >> 16)) >> 8;

  // スネア: サイン波(胴鳴り) + ノイズ(スナッピー)
  int sTone = (snareOsc.next() * (int)(envSnT >> 16)) >> 8;
  int sNoise = (n1 * (int)(envSnN >> 16)) >> 8;
  int snare = (sTone * 3 + sNoise * 4) >> 3;

  // ハイハット: ノイズをハイパス
  hatLp += (((n2 << 8) - hatLp) * hatCoef) >> 8;
  int hp = n2 - (hatLp >> 8);
  int hat = (hp * (int)(envHat >> 16)) >> 9;

  // リムショット: 高めのサイン波 + 短いノイズのクリック
  int rAmp = (int)(envRim >> 16);
  int rim = ((((rimOsc.next() * rAmp) >> 8) * 3) >> 2) + ((n1 * rAmp) >> 10);

  // ドライブ(音色ごと) → ミックス
  int mixed = softClip((kick * driveGain[V_KICK]) >> 4)
            + softClip((snare * driveGain[V_SNARE]) >> 4)
            + softClip((hat * driveGain[V_HAT]) >> 4)
            + softClip((rim * driveGain[V_RIM]) >> 4);

  return MonoOutput::fromNBit(10, mixed).clip();
}


void loop() {
  audioHook();
}


///////////////////////////////////////////////////////////////
////////////////////////FUNCTIONS//////////////////////////////
///////////////////////////////////////////////////////////////

// 簡易ソフトクリップ。入力が大きいほど飽和して歪む
static inline int softClip(int x) {
  int a = (x < 0) ? -x : x;
  if (a > 110) a = 110 + ((a - 110) >> 2);
  if (a > 127) a = 127;
  return (x < 0) ? -a : a;
}

// ノブのピックアップ処理: ロック中は保存値に近づくまで反映しない
void knobPickup(int raw, int &target, bool &locked) {
  if (locked && abs(raw - target) < PICKUP) locked = false;
  if (!locked) target = raw;
}

// FN or 音色が切り替わったら、新しく操作対象になった値をロックする
void onContextChange(bool fn) {
  if (fn) {
    shuffleLocked = true;
    pitchLocked = true;
  } else {
    tempoLocked = true;
    driveLocked = true;
  }
}

void triggerVoice(byte v) {
  switch (v) {
    case V_KICK:
      envKick = ENV_MAX;
      kickPE = 65535;
      kickOsc.setPhase(0);
      break;
    case V_SNARE:
      envSnT = ENV_MAX;
      envSnN = ENV_MAX;
      snareOsc.setPhase(0);
      break;
    case V_HAT:
      envHat = ENV_MAX;
      break;
    case V_RIM:
      envRim = ENV_MAX;
      rimOsc.setPhase(0);
      break;
  }
}

// 1ステップ分の発音判定
void playStep() {
  // ランダムノブ: 30以下は完全OFF、それ以降を0〜100に
  int R = (rand_value < 30) ? 0 : ((rand_value - 30) * 100 / 993);
  bool lastBar = (barCount == 3);
  byte fillStart = lastBar ? 8 : 12;                 // 4小節目は後半丸ごと、他は最後の1拍だけ
  int fillAmt = (R > 50) ? (R - 50) * 2 : 0;         // 半分より右でフィルイン
  if (!lastBar) fillAmt /= 3;
  bool inFill = (currentStep >= fillStart);

  for (byte v = 0; v < VOICE_COUNT; v++) {
    if (muted[v]) continue;
    bool inPat = (patterns[v][patIdx[v]] >> (15 - currentStep)) & 1;
    bool fire = false;

    if (inPat) {
      fire = (rand(100) < densPct[densLevel[v]]);    // 発音頻度
    } else {
      int p = (R * R / 100) * extraW[v] / 100;       // パターン外のランダムトリガー
      if (inFill) p += fillAmt * fillW[v] / 100;     // フィルイン
      if (p > 100) p = 100;
      fire = (rand(100) < p);
    }

    if (fire) triggerVoice(v);
  }
}

///////////////////////////////////////////////////////////////

void InitialDisplay() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(36, 14);
  display.print("Module_02");
  display.setCursor(45, 28);
  display.print("DRUMon");
  display.setCursor(15, 48);
  display.print("Yasuki Nishimura");
  display.display();
  delay(2000);
}

///////////////////////////////////////////////////////////////

void DisplayValue(bool fn) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);

  // 1行目: bpm / shuffle / random (FN押下中は右上に表示)
  display.setCursor(0, 0);
  display.print("bpm");
  display.print(currentBpm);
  display.print(" sh");
  display.print(shuffle_value * 100 / 1023);
  display.print(" rn");
  display.print(rand_value * 100 / 1023);
  if (fn) {
    display.fillRect(106, 0, 22, 8, WHITE);
    display.setTextColor(BLACK);
    display.setCursor(109, 0);
    display.print("FN");
    display.setTextColor(WHITE);
  }

  // 2行目: 選択中の音色 / パターン番号 / 頻度 / ミュート
  display.setCursor(0, 9);
  display.print(voiceNames[selVoice]);
  display.print(" p");
  display.print(patIdx[selVoice] + 1);
  display.print(" d");
  display.print(densPct[densLevel[selVoice]]);
  display.print("%");
  if (muted[selVoice]) display.print(" MUTE");

  // 3行目: drive / pitch (>が現在ノブで操作できる方, *がまだ追いついていない印)
  display.setCursor(0, 18);
  display.print(fn ? " " : ">");
  display.print("drv:");
  display.print(driveVal[selVoice] * 100 / 1023);
  display.print((!fn && driveLocked) ? "*" : " ");
  display.print(fn ? ">" : " ");
  display.print("pit:");
  display.print(pitchVal[selVoice] * 100 / 1023);
  display.print((fn && pitchLocked) ? "*" : " ");

  // ステップグリッド (4音色 x 16ステップ)
  for (byte i = 0; i < STEPS_PER_BAR; i++) {
    int x = 10 + i * 7;
    if (i == lastStep) display.drawFastHLine(x, 28, 5, WHITE);  // 再生位置
    for (byte v = 0; v < VOICE_COUNT; v++) {
      int y = 32 + v * 8;
      bool hit = (patterns[v][patIdx[v]] >> (15 - i)) & 1;
      if (hit) {
        if (muted[v]) display.drawRect(x, y, 5, 6, WHITE);
        else display.fillRect(x, y, 5, 6, WHITE);
      } else {
        display.drawPixel(x + 2, y + 3, WHITE);
      }
    }
  }
  // 左端の音色ラベル(選択中は反転)
  for (byte v = 0; v < VOICE_COUNT; v++) {
    int y = 32 + v * 8;
    if (v == selVoice) {
      display.fillRect(0, y - 1, 8, 8, WHITE);
      display.setTextColor(BLACK);
    } else {
      display.setTextColor(WHITE);
    }
    display.setCursor(1, y);
    display.print(voiceChars[v]);
  }
  display.setTextColor(WHITE);

  display.display();
}
