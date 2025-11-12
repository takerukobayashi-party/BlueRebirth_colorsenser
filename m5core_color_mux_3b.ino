#include <M5Stack.h>
#include <Wire.h>
#include <Adafruit_TCS34725.h>

// M5Stack Port A I2C Hub Unitは内部でTCA9548Aを使用
#define TCAADDR 0x70

// TCS34725センサーのインスタンス
// Integration Time: 50ms, Gain: 60x (高速＋高感度設定)
Adafruit_TCS34725 tcs = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_60X);

// 3つのセンサーのデータを格納する構造体
struct ColorData {
  uint16_t r;
  uint16_t g;
  uint16_t b;
  uint16_t c;
  uint16_t colorTemp;
  uint16_t lux;
  String matchedColor;
  float similarity;
};

// 基準色の定義（全パラメータを含む）
struct ReferenceColor {
  String name;
  uint16_t r, g, b, c;
  uint16_t colorTemp, lux;
};

// 5つの基準色データベース（実測値を設定予定）
// 注意: 以下は仮の値です。実際のセンサー値で校正が必要
ReferenceColor referenceColors[5] = {
  {"Red",    0, 0,  0,  0, 0, 0},
  {"Green",  0,  0, 0,  0, 0, 0},
  {"Blue",   0,  0,  0,  0, 0, 0},
  {"Yellow", 0,  0,  0,  0, 0, 0},
  {"gray",  0,  0,  0,  0, 0, 0}
};

ColorData sensor1, sensor2, sensor3;

// 自動更新の設定
bool autoUpdate = false;
unsigned long lastUpdateTime = 0;
const unsigned long updateInterval = 200; // 200msごとに更新（高速化）

// 校正モード
bool calibrationMode = false;
int calibrationColorIndex = 0;

// デバッグ用：物理的妥当性チェックを無効化
bool skipColorLogicCheck = false;

// TCA9548Aのチャンネルを選択する関数
void tcaSelect(uint8_t channel) {
  if (channel > 7) return;

  Wire.beginTransmission(TCAADDR);
  Wire.write(1 << channel);
  Wire.endTransmission();
}

// Clear値が近いかチェック
bool checkClearSimilarity(const ColorData &data, const ReferenceColor &ref) {
  // Clear値の差を計算
  float d_clear = (float)data.c;
  float r_clear = (float)ref.c;

  if (r_clear == 0) return false; // リファレンスが0の場合は通す

  // Clear値の差の割合を計算
  float clear_ratio = abs(d_clear - r_clear) / r_clear;

  // Clear値の差が20%以内なら近いと判定
  const float threshold = 0.2; // 20%の差まで許容

  return (clear_ratio <= threshold);
}

// RGB（3次元）のコサイン類似度計算関数
float calculateColorSimilarity(const ColorData &data, const ReferenceColor &ref) {
  // RGB値のみ使用
  float d_r = (float)data.r;
  float d_g = (float)data.g;
  float d_b = (float)data.b;

  float r_r = (float)ref.r;
  float r_g = (float)ref.g;
  float r_b = (float)ref.b;

  // 3次元ベクトルの内積（RGBのみ）
  float dotProduct = d_r * r_r + d_g * r_g + d_b * r_b;

  // ベクトルの大きさ（RGBのみ）
  float magnitude1 = sqrt(d_r * d_r + d_g * d_g + d_b * d_b);
  float magnitude2 = sqrt(r_r * r_r + r_g * r_g + r_b * r_b);

  // ゼロ除算を回避
  if (magnitude1 == 0 || magnitude2 == 0) return 0;

  // 3次元コサイン類似度
  return dotProduct / (magnitude1 * magnitude2);
}

// RGB色マッチング関数
void matchColor(ColorData &data) {
  float maxSimilarity = -1.f;
  String bestMatch = "None";
  const float threshold = 0.6; // 類似度の閾値

  for (int i = 0; i < 5; i++) {
    float similarity = calculateColorSimilarity(data, referenceColors[i]);
    if (similarity > maxSimilarity) {
      maxSimilarity = similarity;
      bestMatch = referenceColors[i].name;
    }
    Serial.println(similarity);
  }

  // 類似度が閾値以上でも、RGB値がリファレンスと大きく異なる場合は"None"
  //if (maxSimilarity >= threshold) {
    // 最も類似度の高いリファレンスを見つけて直接比較
    int bestIndex = -1;
    for (int i = 0; i < 5; i++) {
      if (referenceColors[i].name == bestMatch) {
        bestIndex = i;
        break;
      }
    }

    if (!skipColorLogicCheck && bestIndex >= 0 && !checkClearSimilarity(data, referenceColors[bestIndex])) {
      bestMatch = "None";
      //maxSimilarity = 0.0; // 類似度もリセット
    }
  // } else {
  //   bestMatch = "None";
  // }

  data.matchedColor = bestMatch;
  data.similarity = maxSimilarity;
}

// 校正用：センサー1の値を基準色として保存
void saveReferenceColor(int colorIndex, const ColorData &data) {
  if (colorIndex >= 0 && colorIndex < 5) {
    referenceColors[colorIndex].r = data.r;
    referenceColors[colorIndex].g = data.g;
    referenceColors[colorIndex].b = data.b;
    referenceColors[colorIndex].c = data.c;
    referenceColors[colorIndex].colorTemp = data.colorTemp;
    referenceColors[colorIndex].lux = data.lux;
  }
}

// カラーセンサーから値を読み取る関数
void readColorSensor(uint8_t channel, ColorData &data) {
  tcaSelect(channel);
  delay(2); // チャンネル切り替え後の安定化（高速化）

  tcs.getRawData(&data.r, &data.g, &data.b, &data.c);
  data.colorTemp = tcs.calculateColorTemperature(data.r, data.g, data.b);
  data.lux = tcs.calculateLux(data.r, data.g, data.b);

  // 色マッチング実行
  matchColor(data);
}

// ディスプレイに表示する関数
void displayColorData() {
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextSize(1);
  M5.Lcd.setCursor(0, 0);

  // ヘッダー
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.println("TCS34725 x3 + Color Match");
  M5.Lcd.println("-------------------------");
  M5.Lcd.println("");

  // センサー1のデータ表示（Ch0）
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.println("Sensor 1 (Ch0):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor1.r, sensor1.g, sensor1.b, sensor1.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor1.colorTemp, sensor1.lux);
  M5.Lcd.printf("Color: %s (%.2f)\n", sensor1.matchedColor.c_str(), sensor1.similarity);
  M5.Lcd.println("");

  // センサー2のデータ表示（Ch1）
  M5.Lcd.setTextColor(CYAN);
  M5.Lcd.println("Sensor 2 (Ch1):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor2.r, sensor2.g, sensor2.b, sensor2.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor2.colorTemp, sensor2.lux);
  M5.Lcd.printf("Color: %s (%.2f)\n", sensor2.matchedColor.c_str(), sensor2.similarity);
  M5.Lcd.println("");

  // センサー3のデータ表示（Ch2）
  M5.Lcd.setTextColor(MAGENTA);
  M5.Lcd.println("Sensor 3 (Ch2):");
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.printf("R:%4d G:%4d B:%4d C:%4d\n", sensor3.r, sensor3.g, sensor3.b, sensor3.c);
  M5.Lcd.printf("Temp:%4dK Lux:%4d\n", sensor3.colorTemp, sensor3.lux);
  M5.Lcd.printf("Color: %s (%.2f)\n", sensor3.matchedColor.c_str(), sensor3.similarity);
  M5.Lcd.println("");

  // 基準色情報
  M5.Lcd.setTextColor(ORANGE);
  M5.Lcd.println("Colors: Red/Green/Blue/Yellow/White");
  M5.Lcd.println("");

  // 校正モード表示
  if (calibrationMode) {
    M5.Lcd.setTextColor(YELLOW);
    M5.Lcd.printf("CALIBRATION: %s\n", referenceColors[calibrationColorIndex].name.c_str());
    M5.Lcd.setTextColor(WHITE);
    M5.Lcd.println("Place target color on Sensor 1");
    M5.Lcd.println("[B]Save [C]Next Color");
  } else {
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
    M5.Lcd.print("[A]Auto/Calib [B]Update [C]Clear");
  }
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

  if (calibrationMode) {
    // 校正モード時のボタン操作
    if (M5.BtnA.wasPressed()) {
      calibrationMode = false;
      displayColorData();
    }

    if (M5.BtnB.wasPressed()) {
      // センサー1の値を基準色として保存
      readColorSensor(0, sensor1);
      saveReferenceColor(calibrationColorIndex, sensor1);
      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.setCursor(0, 230);
      M5.Lcd.printf("%s saved!", referenceColors[calibrationColorIndex].name.c_str());
      delay(1000);
      displayColorData();
    }

    if (M5.BtnC.wasPressed()) {
      // 次の色に移動
      calibrationColorIndex = (calibrationColorIndex + 1) % 5;
      displayColorData();
    }
  } else {
    // 通常モード時のボタン操作
    if (M5.BtnA.wasPressed()) {
      if (autoUpdate) {
        // 自動更新OFF → 校正モードへ
        autoUpdate = false;
        calibrationMode = true;
        calibrationColorIndex = 0;
      } else {
        // 自動更新ON
        autoUpdate = true;
        lastUpdateTime = millis();
      }
      displayColorData();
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
      sensor1 = {0, 0, 0, 0, 0, 0, "None", 0.0};
      sensor2 = {0, 0, 0, 0, 0, 0, "None", 0.0};
      sensor3 = {0, 0, 0, 0, 0, 0, "None", 0.0};
      displayColorData();
    }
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