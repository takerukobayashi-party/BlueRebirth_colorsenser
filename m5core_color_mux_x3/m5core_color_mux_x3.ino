#include <M5Stack.h>
#include <Wire.h>
#include <Adafruit_TCS34725.h>

// M5Stack Port A I2C Hub Unitは内部でTCA9548Aを使用
#define TCAADDR 0x70

// TCS34725センサーのインスタンス
// Integration Time: 2.4ms, Gain: 1x
Adafruit_TCS34725 tcs = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_2_4MS, TCS34725_GAIN_1X);

// 3つのセンサーのデータを格納する構造体
struct ColorData {
  uint16_t r;
  uint16_t g;
  uint16_t b;
  uint16_t c;
  uint16_t colorTemp;
  uint16_t lux;
};

ColorData sensor1, sensor2, sensor3;

// 自動更新の設定
bool autoUpdate = false;
unsigned long lastUpdateTime = 0;
const unsigned long updateInterval = 500; // 500msごとに更新

// TCA9548Aのチャンネルを選択する関数
void tcaSelect(uint8_t channel) {
  if (channel > 7) return;

  Wire.beginTransmission(TCAADDR);
  Wire.write(1 << channel);
  Wire.endTransmission();
}

// カラーセンサーから値を読み取る関数
void readColorSensor(uint8_t channel, ColorData &data) {
  tcaSelect(channel);
  delay(5); // チャンネル切り替え後の安定化

  tcs.getRawData(&data.r, &data.g, &data.b, &data.c);
  data.colorTemp = tcs.calculateColorTemperature(data.r, data.g, data.b);
  data.lux = tcs.calculateLux(data.r, data.g, data.b);
}

// ディスプレイに表示する関数
void displayColorData() {
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextSize(1);
  M5.Lcd.setCursor(0, 0);

  // ヘッダー
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.println("TCS34725 x3 (Hub Unit)");
  M5.Lcd.println("----------------------");
  M5.Lcd.println("");

  // センサー1のデータ表示（Ch0）
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.println("Sensor 1 (Ch0):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor1.r, sensor1.g, sensor1.b, sensor1.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor1.colorTemp, sensor1.lux);
  M5.Lcd.println("");

  // センサー2のデータ表示（Ch1）
  M5.Lcd.setTextColor(CYAN);
  M5.Lcd.println("Sensor 2 (Ch1):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor2.r, sensor2.g, sensor2.b, sensor2.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor2.colorTemp, sensor2.lux);
  M5.Lcd.println("");

  // センサー3のデータ表示（Ch2）
  M5.Lcd.setTextColor(MAGENTA);
  M5.Lcd.println("Sensor 3 (Ch2):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor3.r, sensor3.g, sensor3.b, sensor3.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor3.colorTemp, sensor3.lux);
  M5.Lcd.println("");

  // 自動更新状態の表示
  M5.Lcd.setCursor(0, 190);
  M5.Lcd.setTextSize(1);
  if (autoUpdate) {
    M5.Lcd.setTextColor(GREEN);
    M5.Lcd.print("AUTO UPDATE: ON ");
  } else {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.print("AUTO UPDATE: OFF");
  }

  // 操作説明
  M5.Lcd.setCursor(0, 210);
  M5.Lcd.setTextSize(1);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.print("[A]Toggle Auto  [B]Manual Update  [C]Clear");
}

void setup() {
  M5.begin();
  M5.Power.begin();

  // I2C初期化（Port A: SDA=21, SCL=22）
  Wire.begin(21, 22);
  Wire.setClock(100000); // 100kHz for stability

  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(10, 10);
  M5.Lcd.println("Initializing...");

  // TCA9548Aの存在確認
  Wire.beginTransmission(TCAADDR);
  byte error = Wire.endTransmission();

  if (error != 0) {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("I2C Hub not detected!");
    M5.Lcd.println("Check connection.");
    while(1) { delay(100); }
  }

  M5.Lcd.println("I2C Hub detected");

  // 各チャンネルのセンサーを初期化
  bool initSuccess = true;

  // センサー1（チャンネル0）の初期化
  tcaSelect(0);
  delay(10);
  if (!tcs.begin()) {
    M5.Lcd.println("Sensor 1 not found!");
    initSuccess = false;
  } else {
    M5.Lcd.println("Sensor 1 OK");
  }

  // センサー2（チャンネル1）の初期化
  tcaSelect(1);
  delay(10);
  if (!tcs.begin()) {
    M5.Lcd.println("Sensor 2 not found!");
    initSuccess = false;
  } else {
    M5.Lcd.println("Sensor 2 OK");
  }

  // センサー3（チャンネル2）の初期化
  tcaSelect(2);
  delay(10);
  if (!tcs.begin()) {
    M5.Lcd.println("Sensor 3 not found!");
    initSuccess = false;
  } else {
    M5.Lcd.println("Sensor 3 OK");
  }

  if (initSuccess) {
    M5.Lcd.println("\nAll sensors ready!");
  } else {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("\nSome sensors failed!");
    M5.Lcd.setTextColor(WHITE);
  }

  delay(2000);

  // 初回の読み取りと表示
  if (initSuccess) {
    readColorSensor(0, sensor1);
    readColorSensor(1, sensor2);
    readColorSensor(2, sensor3);
    displayColorData();
  }
}

void loop() {
  M5.update();

  // ボタンA: 自動更新のON/OFF切り替え
  if (M5.BtnA.wasPressed()) {
    autoUpdate = !autoUpdate;
    displayColorData();
    if (autoUpdate) {
      lastUpdateTime = millis();
    }
  }

  // ボタンB: 手動更新（自動更新OFF時のみ）
  if (M5.BtnB.wasPressed() && !autoUpdate) {
    readColorSensor(0, sensor1);
    readColorSensor(1, sensor2);
    readColorSensor(2, sensor3);
    displayColorData();
  }

  // ボタンC: 画面クリア/リセット
  if (M5.BtnC.wasPressed()) {
    autoUpdate = false;
    sensor1 = {0, 0, 0, 0, 0, 0};
    sensor2 = {0, 0, 0, 0, 0, 0};
    sensor3 = {0, 0, 0, 0, 0, 0};
    displayColorData();
  }

  // 自動更新処理
  if (autoUpdate) {
    unsigned long currentTime = millis();
    if (currentTime - lastUpdateTime >= updateInterval) {
      readColorSensor(0, sensor1);
      readColorSensor(1, sensor2);
      readColorSensor(2, sensor3);
      displayColorData();
      lastUpdateTime = currentTime;
    }
  }

  delay(10);
}