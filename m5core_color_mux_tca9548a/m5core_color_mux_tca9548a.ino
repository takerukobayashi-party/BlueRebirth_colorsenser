#include <M5Stack.h>
#include <Wire.h>
#include <Adafruit_TCS34725.h>

// TCA9548A I2Cマルチプレクサのアドレス
#define TCAADDR 0x70

// TCS34725の設定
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

  if (tcs.begin()) {
    tcs.getRawData(&data.r, &data.g, &data.b, &data.c);
    data.colorTemp = tcs.calculateColorTemperature(data.r, data.g, data.b);
    data.lux = tcs.calculateLux(data.r, data.g, data.b);
  } else {
    // エラー時は0で初期化
    data.r = 0;
    data.g = 0;
    data.b = 0;
    data.c = 0;
    data.colorTemp = 0;
    data.lux = 0;
  }
}

// ディスプレイに表示する関数
void displayColorData() {
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(0, 0);

  // ヘッダー
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.println("TCS34725 x3 Color Sensor");
  M5.Lcd.println("------------------------");

  // センサー1のデータ表示
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.println("Sensor 1 (Ch0):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d\n", sensor1.r, sensor1.g, sensor1.b);
  M5.Lcd.printf("Clear:%4d Temp:%4dK\n", sensor1.c, sensor1.colorTemp);
  M5.Lcd.printf("Lux:%4d\n", sensor1.lux);
  M5.Lcd.println("");

  // センサー2のデータ表示
  M5.Lcd.setTextColor(CYAN);
  M5.Lcd.println("Sensor 2 (Ch1):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d\n", sensor2.r, sensor2.g, sensor2.b);
  M5.Lcd.printf("Clear:%4d Temp:%4dK\n", sensor2.c, sensor2.colorTemp);
  M5.Lcd.printf("Lux:%4d\n", sensor2.lux);
  M5.Lcd.println("");

  // センサー3のデータ表示
  M5.Lcd.setTextColor(MAGENTA);
  M5.Lcd.println("Sensor 3 (Ch2):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d\n", sensor3.r, sensor3.g, sensor3.b);
  M5.Lcd.printf("Clear:%4d Temp:%4dK\n", sensor3.c, sensor3.colorTemp);
  M5.Lcd.printf("Lux:%4d\n", sensor3.lux);

  // 操作説明
  M5.Lcd.setCursor(0, 230);
  M5.Lcd.setTextSize(1);
  M5.Lcd.setTextColor(GREEN);
  M5.Lcd.print("Press any button to update");
}

void setup() {
  M5.begin();
  M5.Power.begin();

  // I2C初期化（M5Stack標準のSDA:21, SCL:22を使用）
  Wire.begin(21, 22);

  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(10, 10);
  M5.Lcd.println("Initializing...");

  // 各チャンネルのセンサーを初期化
  bool initSuccess = true;

  // センサー1（チャンネル0）の初期化
  tcaSelect(0);
  if (!tcs.begin()) {
    M5.Lcd.println("Sensor 1 not found!");
    initSuccess = false;
  } else {
    M5.Lcd.println("Sensor 1 OK");
  }

  // センサー2（チャンネル1）の初期化
  tcaSelect(1);
  if (!tcs.begin()) {
    M5.Lcd.println("Sensor 2 not found!");
    initSuccess = false;
  } else {
    M5.Lcd.println("Sensor 2 OK");
  }

  // センサー3（チャンネル2）の初期化
  tcaSelect(2);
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
  readColorSensor(0, sensor1);
  readColorSensor(1, sensor2);
  readColorSensor(2, sensor3);
  displayColorData();
}

void loop() {
  M5.update();

  // いずれかのボタンが押されたら更新
  if (M5.BtnA.wasPressed() || M5.BtnB.wasPressed() || M5.BtnC.wasPressed()) {
    // 各センサーから値を読み取る
    readColorSensor(0, sensor1);
    readColorSensor(1, sensor2);
    readColorSensor(2, sensor3);

    // 画面を更新
    displayColorData();
  }

  delay(10);
}