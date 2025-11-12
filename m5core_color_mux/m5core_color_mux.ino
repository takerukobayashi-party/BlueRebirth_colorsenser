#include <M5Stack.h>
#include <Wire.h>
#include <Adafruit_TCS34725.h>
#include <Preferences.h>
#include <Ethernet.h>
#include <EthernetUdp.h>
#include <esp_task_wdt.h>

Preferences preferences;

// ウォッチドッグタイマー設定
#define WDT_TIMEOUT 10  // 10秒でタイムアウト（ハングアップと判定）
hw_timer_t *watchdogTimer = NULL;

// ネットワーク設定プリセット構造体
struct NetworkConfig {
  byte mac[6];
  IPAddress localIP;
  IPAddress serverIP;
  unsigned int serverPort;
};

// 4つのネットワーク設定プリセット
NetworkConfig networkPresets[4] = {
  // Preset 1
  {
    {0xC0, 0xA8, 0x00, 0x24, 0xFE, 0xED},  // MAC
    IPAddress(192, 168, 0, 24),             // Local IP
    IPAddress(192, 168, 0, 255),            // Server IP
    7001                                    // Server Port
  },
  // Preset 2
  {
    {0xC0, 0xA8, 0x00, 0x34, 0xFE, 0xED},  // MAC
    IPAddress(192, 168, 0, 34),             // Local IP
    IPAddress(192, 168, 0, 255),            // Server IP
    7002                                    // Server Port
  },
  // Preset 3
  {
    {0xC0, 0xA8, 0x00, 0x44, 0xFE, 0xED},  // MAC
    IPAddress(192, 168, 0, 44),             // Local IP
    IPAddress(192, 168, 0, 255),            // Server IP
    7003                                    // Server Port
  },
  // Preset 4
  {
    {0xC0, 0xA8, 0x00, 0x54, 0xFE, 0xED},  // MAC
    IPAddress(192, 168, 0, 54),             // Local IP
    IPAddress(192, 168, 0, 255),            // Server IP
    7004                                    // Server Port
  }
};

// 現在選択中のプリセット番号（0-3）
int currentPreset = 0;

// 共通ネットワーク設定
IPAddress subnet(255, 255, 255, 0);      // サブネットマスク
IPAddress gateway(192, 168, 0, 254);     // ゲートウェイ
IPAddress dns(192, 168, 0, 254);         // DNS（通常はゲートウェイと同じ）

EthernetUDP udp;

// UDP送信設定
unsigned long lastUdpSendTime = 0;
const unsigned long udpSendInterval = 33; // 33msごとに送信（約30fps）
unsigned long lastEthernetMaintainTime = 0;
const unsigned long ethernetMaintainInterval = 5000; // 5秒ごとにmaintain()を呼び出す
bool ethernetEnabled = false;
bool udpInitialized = false; // UDP初期化フラグ

// グループ確定ロジック用
int groupA_history[3][3] = {{0}}; // [sensor 0-2][history 0-2]
int groupB_history[3][3] = {{0}}; // [sensor 0-2][history 0-2]
int groupA_confirmed[3] = {0};    // センサー1~3の確定値
int groupB_confirmed[3] = {0};    // センサー4~6の確定値
int history_index = 0;

// M5Stack Port A I2C Hub Unitは内部でTCA9548Aを使用
#define TCAADDR 0x70

// TCS34725センサーのインスタンス
// Integration Time: 50ms, Gain: 60x (高速＋高感度設定)
Adafruit_TCS34725 tcs = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_60X);

// 6つのセンサーのデータを格納する構造体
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

// 6つの基準色データベース（実測値を設定予定）
// 注意: 以下は仮の値です。実際のセンサー値で校正が必要
ReferenceColor referenceColors[6] = {
  {"Red",    0, 0,  0,  0, 0, 0},
  {"Green",  0,  0, 0,  0, 0, 0},
  {"Blue",   0,  0,  0,  0, 0, 0},
  {"Yellow", 0,  0,  0,  0, 0, 0},
  {"Purple", 0,  0,  0,  0, 0, 0},
  {"Gray",   0,  0,  0,  0, 0, 0}
};

// 各センサー用の基準色データベース（6センサー × 6色）
ReferenceColor sensorReferenceColors[6][6];  // [sensor][color]

ColorData sensor1, sensor2, sensor3, sensor4, sensor5, sensor6;

// 自動更新の設定
bool autoUpdate = true;
unsigned long lastUpdateTime = 0;
const unsigned long updateInterval = 200; // 200msごとに更新（高速化）

// 校正モード
bool calibrationMode = false;

// センサー校正モード（色登録）
bool sensorCalibrationMode = false;
int calibrationSensorIndex = 0;   // 現在校正中のセンサー (0-5)
int calibrationColorIndex = 0;    // 現在校正中の色 (0-5)

// ネットワーク設定モード
bool networkConfigMode = false;
int selectedPreset = 0;           // 設定モードで選択中のプリセット (0-3)

// ウォッチドッグ用カウンタ
unsigned long lastWatchdogFeed = 0;
const unsigned long watchdogFeedInterval = 500; // 500msごとにウォッチドッグをリセット

// デバッグ用：物理的妥当性チェックを無効化
bool skipColorLogicCheck = false;

// テストモード：カラーセンサーなしでネットワークテスト用
#define TEST_MODE_NO_SENSOR false  // true にするとセンサーなしで動作

// センサー個別校正データ
struct SensorCalibration {
  float r_offset;
  float g_offset;
  float b_offset;
  float r_scale;
  float g_scale;
  float b_scale;
};

// 6つのセンサーの校正データ（初期値は補正なし）
SensorCalibration sensorCal[6] = {
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0},  // Sensor 1
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0},  // Sensor 2
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0},  // Sensor 3
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0},  // Sensor 4
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0},  // Sensor 5
  {0.0, 0.0, 0.0, 1.0, 1.0, 1.0}   // Sensor 6
};

// ウォッチドッグタイマーの初期化
void initWatchdog() {
  Serial.println("Initializing watchdog timer...");

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  // ESP32 Arduino Core 3.x 以降（ESP-IDF v5.1以降の新API）
  esp_task_wdt_config_t wdt_config = {
    .timeout_ms = WDT_TIMEOUT * 1000,  // タイムアウト時間をミリ秒で指定
    .idle_core_mask = 0,                // アイドルタスクを監視しない
    .trigger_panic = true               // タイムアウト時にパニックして再起動
  };

  esp_err_t err = esp_task_wdt_init(&wdt_config);
  if (err == ESP_OK) {
    esp_task_wdt_add(NULL); // 現在のタスク（loopタスク）を監視対象に追加
    Serial.println("Watchdog timer enabled (API v3.x)");
  } else {
    Serial.printf("Watchdog init failed: %d\n", err);
  }
#else
  // ESP32 Arduino Core 2.x 以前（旧API）
  esp_task_wdt_init(WDT_TIMEOUT, true); // タイムアウト秒数、パニック有効
  esp_task_wdt_add(NULL); // 現在のタスク（loopタスク）を監視対象に追加
  Serial.println("Watchdog timer enabled (API v2.x)");
#endif
}

// ウォッチドッグタイマーをリセット（餌やり）
void feedWatchdog() {
  esp_task_wdt_reset();
}

// TCA9548Aのチャンネルを選択する関数
bool tcaSelect(uint8_t channel) {
  if (channel > 7) return false;

  Wire.beginTransmission(TCAADDR);
  Wire.write(1 << channel);
  byte error = Wire.endTransmission();

  if (error != 0) {
    Serial.printf("TCA9548A channel %d select error: %d\n", channel, error);
    return false;
  }
  return true;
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
  const float threshold = 0.3; // 20%の差まで許容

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

// RGB色マッチング関数（センサー別基準色使用）
void matchColor(ColorData &data, int sensorIndex) {
  float maxSimilarity = -1.f;
  String bestMatch = "None";
  const float threshold = 0.6; // 類似度の閾値

  for (int i = 0; i < 6; i++) {
    float similarity = calculateColorSimilarity(data, sensorReferenceColors[sensorIndex][i]);
    if (similarity > maxSimilarity) {
      maxSimilarity = similarity;
      bestMatch = sensorReferenceColors[sensorIndex][i].name;
    }
  }

  // Clear値チェック
  int bestIndex = -1;
  for (int i = 0; i < 6; i++) {
    if (sensorReferenceColors[sensorIndex][i].name == bestMatch) {
      bestIndex = i;
      break;
    }
  }

  if (!skipColorLogicCheck && bestIndex >= 0 && !checkClearSimilarity(data, sensorReferenceColors[sensorIndex][bestIndex])) {
    bestMatch = "None";
  }

  data.matchedColor = bestMatch;
  data.similarity = maxSimilarity;
}

// グローバル基準色保存機能
void saveReferenceColor(int colorIndex, const ColorData &data) {
  if (colorIndex >= 0 && colorIndex < 6) {
    referenceColors[colorIndex].r = data.r;
    referenceColors[colorIndex].g = data.g;
    referenceColors[colorIndex].b = data.b;
    referenceColors[colorIndex].c = data.c;
    referenceColors[colorIndex].colorTemp = data.colorTemp;
    referenceColors[colorIndex].lux = data.lux;

    // 全センサーの基準色も更新
    for (int sensor = 0; sensor < 6; sensor++) {
      sensorReferenceColors[sensor][colorIndex] = referenceColors[colorIndex];
    }
  }
}

// センサー別色保存機能
void saveSensorReferenceColor(int sensorIndex, int colorIndex, const ColorData &data) {
  if (sensorIndex >= 0 && sensorIndex < 6 && colorIndex >= 0 && colorIndex < 6) {
    sensorReferenceColors[sensorIndex][colorIndex].name = referenceColors[colorIndex].name;
    sensorReferenceColors[sensorIndex][colorIndex].r = data.r;
    sensorReferenceColors[sensorIndex][colorIndex].g = data.g;
    sensorReferenceColors[sensorIndex][colorIndex].b = data.b;
    sensorReferenceColors[sensorIndex][colorIndex].c = data.c;
    sensorReferenceColors[sensorIndex][colorIndex].colorTemp = data.colorTemp;
    sensorReferenceColors[sensorIndex][colorIndex].lux = data.lux;
  }
}

// 校正データを不揮発性メモリに保存
void saveCalibrationToMemory() {
  preferences.begin("colorsensor", false);

  for (int sensor = 0; sensor < 6; sensor++) {
    for (int color = 0; color < 6; color++) {
      char key[16];
      sprintf(key, "s%dc%dr", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].r);
      sprintf(key, "s%dc%dg", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].g);
      sprintf(key, "s%dc%db", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].b);
      sprintf(key, "s%dc%dc", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].c);
      sprintf(key, "s%dc%dt", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].colorTemp);
      sprintf(key, "s%dc%dl", sensor, color);
      preferences.putUShort(key, sensorReferenceColors[sensor][color].lux);
    }
  }

  preferences.end();
}

// 校正データを不揮発性メモリから読み込み
void loadCalibrationFromMemory() {
  preferences.begin("colorsensor", true);

  for (int sensor = 0; sensor < 6; sensor++) {
    for (int color = 0; color < 6; color++) {
      char key[16];
      sprintf(key, "s%dc%dr", sensor, color);
      uint16_t r = preferences.getUShort(key, 0);

      // データが存在する場合のみ読み込み
      if (r > 0) {
        sensorReferenceColors[sensor][color].r = r;
        sprintf(key, "s%dc%dg", sensor, color);
        sensorReferenceColors[sensor][color].g = preferences.getUShort(key, 0);
        sprintf(key, "s%dc%db", sensor, color);
        sensorReferenceColors[sensor][color].b = preferences.getUShort(key, 0);
        sprintf(key, "s%dc%dc", sensor, color);
        sensorReferenceColors[sensor][color].c = preferences.getUShort(key, 0);
        sprintf(key, "s%dc%dt", sensor, color);
        sensorReferenceColors[sensor][color].colorTemp = preferences.getUShort(key, 0);
        sprintf(key, "s%dc%dl", sensor, color);
        sensorReferenceColors[sensor][color].lux = preferences.getUShort(key, 0);
      }
    }
  }

  preferences.end();
}

// 全ての校正データをクリア
void clearAllCalibration() {
  preferences.begin("colorsensor", false);
  preferences.clear();
  preferences.end();

  // メモリ上のデータもリセット
  for (int sensor = 0; sensor < 6; sensor++) {
    for (int color = 0; color < 6; color++) {
      sensorReferenceColors[sensor][color] = referenceColors[color];
    }
  }
}

// ネットワークプリセットを不揮発性メモリに保存
void saveNetworkPreset() {
  preferences.begin("network", false);
  preferences.putInt("preset", currentPreset);
  preferences.end();
}

// ネットワークプリセットを不揮発性メモリから読み込み
void loadNetworkPreset() {
  preferences.begin("network", true);
  currentPreset = preferences.getInt("preset", 0); // デフォルトはPreset 0
  if (currentPreset < 0 || currentPreset > 3) {
    currentPreset = 0; // 範囲外の場合は0にリセット
  }
  preferences.end();
}

// ネットワークプリセットを適用してEthernetを再初期化
void applyNetworkPreset(int preset) {
  if (preset < 0 || preset > 3) return;

  currentPreset = preset;

  // Ethernet再初期化
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(10, 10);
  M5.Lcd.println("Applying Preset...");
  M5.Lcd.printf("Preset %d\n", preset + 1);

  // 現在のEthernet接続を終了
  // W5500のCS pinを設定（GPIO 26）
  Ethernet.init(26);

  M5.Lcd.println("Starting Ethernet...");
  // 選択したプリセットで初期化
  Ethernet.begin(networkPresets[preset].mac,
                 networkPresets[preset].localIP,
                 dns, gateway, subnet);
  delay(1000);

  // リンク確認
  if (Ethernet.linkStatus() == LinkOFF) {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("Ethernet cable not connected");
    M5.Lcd.setTextColor(YELLOW);
    M5.Lcd.println("Continue without LAN");
    ethernetEnabled = false;
    udpInitialized = false;
    delay(2000);
  } else {
    M5.Lcd.setTextColor(GREEN);
    M5.Lcd.println("Ethernet OK");
    M5.Lcd.print("IP: ");
    M5.Lcd.println(Ethernet.localIP());
    M5.Lcd.printf("Server: %d.%d.%d.%d:%d\n",
                  networkPresets[preset].serverIP[0],
                  networkPresets[preset].serverIP[1],
                  networkPresets[preset].serverIP[2],
                  networkPresets[preset].serverIP[3],
                  networkPresets[preset].serverPort);
    ethernetEnabled = true;

    // UDP再初期化（エラーチェック付き）
    udp.stop(); // 既存の接続をクローズ
    if (udp.begin(8888)) {
      udpInitialized = true;
      M5.Lcd.setTextColor(CYAN);
      M5.Lcd.println("UDP re-initialized");
      Serial.println("UDP re-initialized");
    } else {
      udpInitialized = false;
      M5.Lcd.setTextColor(YELLOW);
      M5.Lcd.println("UDP init later");
      Serial.println("UDP will initialize on first send");
    }

    delay(2000);
  }
}

// 色名からインデックスを取得
// NONE=0, Red=1, Green=2, Blue=3, Yellow=4, Purple=5, Gray=6
int getColorIndex(const String &colorName) {
  if (colorName == "Red") return 1;
  if (colorName == "Green") return 2;
  if (colorName == "Blue") return 3;
  if (colorName == "Yellow") return 4;
  if (colorName == "Purple") return 5;
  if (colorName == "Gray") return 6;
  return 0; // None
}

// グループの全センサーが3回連続同じ値かチェック
bool checkGroupStable(int history[3][3]) {
  for (int sensor = 0; sensor < 3; sensor++) {
    int first_value = history[sensor][0];
    for (int h = 1; h < 3; h++) {
      if (history[sensor][h] != first_value) {
        return false;
      }
    }
  }
  return true;
}

// センサー値を履歴に追加し、確定値を更新
void updateGroupValues() {
  ColorData sensors[6] = {sensor1, sensor2, sensor3, sensor4, sensor5, sensor6};

  // 履歴を更新（循環バッファ方式）
  for (int i = 0; i < 3; i++) {
    groupA_history[i][history_index] = getColorIndex(sensors[i].matchedColor);
    groupB_history[i][history_index] = getColorIndex(sensors[i + 3].matchedColor);
  }

  history_index = (history_index + 1) % 3;

  // Aグループが3回連続安定していれば確定値を更新
  if (checkGroupStable(groupA_history)) {
    for (int i = 0; i < 3; i++) {
      groupA_confirmed[i] = groupA_history[i][0];
    }
  }

  // Bグループが3回連続安定していれば確定値を更新
  if (checkGroupStable(groupB_history)) {
    for (int i = 0; i < 3; i++) {
      groupB_confirmed[i] = groupB_history[i][0];
    }
  }
}

// UDPでセンサーデータを送信（確定値を使用）
void sendUdpStatus() {
  if (!ethernetEnabled) return;

  // UDP未初期化の場合は初期化を試行
  if (!udpInitialized) {
    udp.stop(); // 念のため既存の接続をクローズ
    if (udp.begin(8888)) { // ローカルポートでUDP開始
      udpInitialized = true;
      Serial.println("UDP initialized successfully");
    } else {
      Serial.println("UDP initialization failed");
      return;
    }
  }

  // Aグループの判定：1つでもnone(0)があれば全部none
  bool groupA_hasNone = false;
  for (int i = 0; i < 3; i++) {
    if (groupA_confirmed[i] == 0) {
      groupA_hasNone = true;
      break;
    }
  }

  // Bグループの判定：1つでもnone(0)があれば全部none
  bool groupB_hasNone = false;
  for (int i = 0; i < 3; i++) {
    if (groupB_confirmed[i] == 0) {
      groupB_hasNone = true;
      break;
    }
  }

  // CSV形式でデータ作成
  String csv = "";

  // Aグループ（センサー1~3）
  for (int i = 0; i < 3; i++) {
    if (i > 0) csv += ", ";
    if (groupA_hasNone) {
      csv += "0";  // 1つでもnoneがあれば全部none
    } else {
      csv += String(groupA_confirmed[i]);
    }
  }

  // Bグループ（センサー4~6）
  for (int i = 0; i < 3; i++) {
    csv += ", ";
    if (groupB_hasNone) {
      csv += "0";  // 1つでもnoneがあれば全部none
    } else {
      csv += String(groupB_confirmed[i]);
    }
  }

  Serial.print("Sending: ");
  Serial.println(csv);

  // UDP送信（現在のプリセット設定を使用）
  int result = udp.beginPacket(networkPresets[currentPreset].serverIP,
                                networkPresets[currentPreset].serverPort);
  if (result == 0) {
    Serial.println("UDP beginPacket failed");
    udpInitialized = false; // 次回再初期化を試みる
    return;
  }

  udp.print(csv);
  result = udp.endPacket();

  if (result == 0) {
    Serial.println("UDP endPacket failed");
    udpInitialized = false; // 次回再初期化を試みる
  }
}

// センサー値を校正する関数
void calibrateValues(uint8_t sensorIndex, ColorData &data) {
  if (sensorIndex >= 6) return;

  // オフセット補正とスケール補正を適用
  data.r = max(0, (int)((data.r + sensorCal[sensorIndex].r_offset) * sensorCal[sensorIndex].r_scale));
  data.g = max(0, (int)((data.g + sensorCal[sensorIndex].g_offset) * sensorCal[sensorIndex].g_scale));
  data.b = max(0, (int)((data.b + sensorCal[sensorIndex].b_offset) * sensorCal[sensorIndex].b_scale));
}

// カラーセンサーから値を読み取る関数
bool readColorSensor(uint8_t channel, ColorData &data) {
#if TEST_MODE_NO_SENSOR
  // テストモード：ダミーデータを生成（サイクリックに変化）
  static unsigned long testCounter = 0;
  testCounter++;

  // チャンネルごとに異なる色をシミュレート
  int colorIndex = (channel + (testCounter / 10)) % 6; // 10回ごとに色が変わる

  // 色ごとのダミーRGB値
  const uint16_t testColors[6][3] = {
    {200, 50, 50},   // Red
    {50, 200, 50},   // Green
    {50, 50, 200},   // Blue
    {200, 200, 50},  // Yellow
    {150, 50, 150},  // Purple
    {100, 100, 100}  // Gray
  };

  data.r = testColors[colorIndex][0];
  data.g = testColors[colorIndex][1];
  data.b = testColors[colorIndex][2];
  data.c = (data.r + data.g + data.b) / 3;
  data.colorTemp = 5000;
  data.lux = 100;

  // 色マッチング実行
  matchColor(data, channel);

  return true;
#else
  // 通常モード：実際のセンサーから読み取り
  // チャンネル選択のエラーチェック
  if (!tcaSelect(channel)) {
    Serial.printf("Failed to select channel %d\n", channel);
    // エラー時は前回の値を保持
    return false;
  }

  delay(2); // チャンネル切り替え後の安定化（高速化）

  // I2Cタイムアウト設定（デフォルトは50ms、念のため100msに延長）
  Wire.setTimeOut(100);

  // センサーからデータ取得を試行
  uint16_t r_temp, g_temp, b_temp, c_temp;

  // TCS34725のデータ取得は内部でI2C通信するため、エラーが起きる可能性がある
  // 一時変数に取得してから代入することで、エラー時に元のデータを保持
  tcs.getRawData(&r_temp, &g_temp, &b_temp, &c_temp);

  // データが明らかに異常（全部0）の場合はスキップ
  if (r_temp == 0 && g_temp == 0 && b_temp == 0 && c_temp == 0) {
    Serial.printf("Sensor %d returned zero values\n", channel);
    return false;
  }

  // 正常なデータなら更新
  data.r = r_temp;
  data.g = g_temp;
  data.b = b_temp;
  data.c = c_temp;

  // センサー個別校正を適用
  calibrateValues(channel, data);

  data.colorTemp = tcs.calculateColorTemperature(data.r, data.g, data.b);
  data.lux = tcs.calculateLux(data.r, data.g, data.b);

  // 色マッチング実行（センサー別基準色使用）
  matchColor(data, channel);

  return true;
#endif
}

// 色名から表示色を取得
uint16_t getColorForName(const String &colorName) {
  if (colorName == "Red") return RED;
  if (colorName == "Green") return GREEN;
  if (colorName == "Blue") return BLUE;
  if (colorName == "Yellow") return YELLOW;
  if (colorName == "Purple") return MAGENTA;
  if (colorName == "Gray") return 0x7BEF; // 灰色 (RGB565)
  return WHITE; // "None"の場合は白
}

// ネットワーク設定画面を表示
void displayNetworkConfig() {
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.setCursor(0, 10);
  M5.Lcd.println("NETWORK CONFIG");
  M5.Lcd.println("");

  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(1);

  // 4つのプリセットを表示
  for (int i = 0; i < 4; i++) {
    int y = 50 + i * 40;
    M5.Lcd.setCursor(10, y);

    // 選択中のプリセットをハイライト
    if (i == selectedPreset) {
      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.print("> ");
    } else {
      M5.Lcd.setTextColor(WHITE);
      M5.Lcd.print("  ");
    }

    // プリセット番号
    M5.Lcd.printf("Preset %d", i + 1);

    // 現在使用中のプリセットにマーク
    if (i == currentPreset) {
      M5.Lcd.setTextColor(CYAN);
      M5.Lcd.print(" [CURRENT]");
    }

    // プリセット詳細を次の行に表示
    M5.Lcd.setCursor(30, y + 10);
    M5.Lcd.setTextColor(WHITE);
    M5.Lcd.printf("IP:%d.%d.%d.%d",
                  networkPresets[i].localIP[0],
                  networkPresets[i].localIP[1],
                  networkPresets[i].localIP[2],
                  networkPresets[i].localIP[3]);

    M5.Lcd.setCursor(30, y + 20);
    M5.Lcd.printf("MAC:%02X:%02X:%02X:%02X:%02X:%02X",
                  networkPresets[i].mac[0],
                  networkPresets[i].mac[1],
                  networkPresets[i].mac[2],
                  networkPresets[i].mac[3],
                  networkPresets[i].mac[4],
                  networkPresets[i].mac[5]);
  }

  // 操作説明
  M5.Lcd.setCursor(0, 210);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.println("[C]Exit [B]Apply [A]Next");
}

// ディスプレイに表示する関数
void displayColorData() {
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(0, 0);

  // ヘッダー
  M5.Lcd.setTextColor(WHITE);
#if TEST_MODE_NO_SENSOR
  M5.Lcd.print("Color x6 ");
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.println("[TEST]");
#else
  M5.Lcd.println("Color x6");
#endif
  M5.Lcd.println("");

  // センサーデータ配列
  ColorData sensors[6] = {sensor1, sensor2, sensor3, sensor4, sensor5, sensor6};

  // 2行 x 3列でセンサー表示
  for (int row = 0; row < 2; row++) {
    for (int col = 0; col < 3; col++) {
      int idx = row * 3 + col;
      int x = col * 107;
      int y = 40 + row * 80;

      // センサー番号
      M5.Lcd.setCursor(x, y);
      M5.Lcd.setTextColor(WHITE);
      M5.Lcd.setTextSize(1);
      M5.Lcd.printf("S%d", idx + 1);

      // 色名と類似度
      M5.Lcd.setCursor(x, y + 12);
      M5.Lcd.setTextSize(2);
      uint16_t color = getColorForName(sensors[idx].matchedColor);
      M5.Lcd.setTextColor(color);
      M5.Lcd.printf("%s", sensors[idx].matchedColor.c_str());

      // RGBC値
      M5.Lcd.setCursor(x, y + 32);
      M5.Lcd.setTextSize(1);
      M5.Lcd.setTextColor(WHITE);
      M5.Lcd.printf("R:%d", sensors[idx].r);
      M5.Lcd.setCursor(x, y + 40);
      M5.Lcd.printf("G:%d", sensors[idx].g);
      M5.Lcd.setCursor(x, y + 48);
      M5.Lcd.printf("B:%d", sensors[idx].b);
      M5.Lcd.setCursor(x, y + 56);
      M5.Lcd.printf("C:%d", sensors[idx].c);
    }
  }

  M5.Lcd.setTextSize(1);

  // 校正モード表示（上下反転後: 左C, 中央B, 右A）
  if (sensorCalibrationMode) {
    M5.Lcd.setTextColor(YELLOW);
    M5.Lcd.printf("SENSOR %d: %s\n", calibrationSensorIndex + 1, referenceColors[calibrationColorIndex].name.c_str());
    M5.Lcd.setTextColor(WHITE);
    M5.Lcd.printf("Place %s on Sensor %d\n", referenceColors[calibrationColorIndex].name.c_str(), calibrationSensorIndex + 1);
    M5.Lcd.println("[B]Save [A]Next [C]Exit");
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("Hold [C] 2sec to clear all");
  } else if (calibrationMode) {
    M5.Lcd.setTextColor(YELLOW);
    M5.Lcd.printf("COLOR CALIBRATION: %s\n", referenceColors[calibrationColorIndex].name.c_str());
    M5.Lcd.setTextColor(WHITE);
    M5.Lcd.println("Place target color on all sensors");
    M5.Lcd.println("[B]Save All [A]Next [C]Exit");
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

    // Ethernetステータス
    if (ethernetEnabled) {
      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.print(" UDP:ON");
    }

    // ネットワークプリセット表示
    M5.Lcd.setCursor(0, 200);
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(CYAN);
    M5.Lcd.printf("NET:Preset%d", currentPreset + 1);

    // 操作説明（上下反転後: 左C, 中央B, 右A）
    M5.Lcd.setCursor(0, 210);
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(WHITE);
    M5.Lcd.print("[C]Auto/Col [B]Updt/Net [A]Sens");
  }
}

void setup() {
  M5.begin();
  M5.Power.begin();

  // シリアル通信開始（ウォッチドッグのログ出力用）
  Serial.begin(115200);
  delay(100);

  // ウォッチドッグタイマーを初期化
  initWatchdog();

  M5.Lcd.begin();
  // 画面を上下反転（180度回転）
  //M5.Lcd.setRotation(3);

  // センサー別基準色データベースを初期化
  for (int sensor = 0; sensor < 6; sensor++) {
    for (int color = 0; color < 6; color++) {
      sensorReferenceColors[sensor][color] = referenceColors[color];
    }
  }

  // 保存された校正データを読み込み
  loadCalibrationFromMemory();

  // 保存されたネットワークプリセットを読み込み
  loadNetworkPreset();

  // ウォッチドッグリセット（校正データ読み込み完了）
  feedWatchdog();

  // Ethernet初期化（POEBASE W5500）
  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(10, 10);
  M5.Lcd.println("Initializing...");
  M5.Lcd.printf("Using Preset %d\n", currentPreset + 1);

  // W5500のCS pinを設定（GPIO 26）
  Ethernet.init(26);

  M5.Lcd.println("Starting Ethernet...");
  // 保存されたプリセットで初期化
  Ethernet.begin(networkPresets[currentPreset].mac,
                 networkPresets[currentPreset].localIP,
                 dns, gateway, subnet);
  delay(1000);

  // ウォッチドッグリセット（Ethernet初期化完了）
  feedWatchdog();

  // リンク確認
  if (Ethernet.linkStatus() == LinkOFF) {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("Ethernet cable not connected");
    M5.Lcd.setTextColor(YELLOW);
    M5.Lcd.println("Continue without LAN");
    ethernetEnabled = false;
    delay(2000);
  } else {
    M5.Lcd.setTextColor(GREEN);
    M5.Lcd.println("Ethernet OK");
    M5.Lcd.print("IP: ");
    M5.Lcd.println(Ethernet.localIP());
    M5.Lcd.printf("Server: %d.%d.%d.%d:%d\n",
                  networkPresets[currentPreset].serverIP[0],
                  networkPresets[currentPreset].serverIP[1],
                  networkPresets[currentPreset].serverIP[2],
                  networkPresets[currentPreset].serverIP[3],
                  networkPresets[currentPreset].serverPort);
    ethernetEnabled = true;

    // UDP初期化（エラーチェック付き）
    if (udp.begin(8888)) {
      udpInitialized = true;
      M5.Lcd.setTextColor(CYAN);
      M5.Lcd.println("UDP initialized");
      Serial.println("UDP initialized in setup");
    } else {
      M5.Lcd.setTextColor(YELLOW);
      M5.Lcd.println("UDP init later");
      Serial.println("UDP will initialize on first send");
    }

    delay(2000);
  }

  // ウォッチドッグリセット（Ethernet設定完了）
  feedWatchdog();

#if !TEST_MODE_NO_SENSOR
  // I2C初期化（Port A: SDA=21, SCL=22）
  // テストモード時はI2Cを初期化しない
  Wire.begin(21, 22);
  Wire.setClock(100000); // 100kHz for stability
#endif

  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(2);
  M5.Lcd.setCursor(10, 10);
  M5.Lcd.println("Initializing...");

  bool initSuccess = true;

#if TEST_MODE_NO_SENSOR
  // テストモード：センサー初期化をスキップ
  M5.Lcd.setTextColor(YELLOW);
  M5.Lcd.println("TEST MODE");
  M5.Lcd.println("No sensor required");
  M5.Lcd.setTextColor(GREEN);
  M5.Lcd.println("Simulating 6 sensors");
  initSuccess = true;
  delay(1000);
#else
  // 通常モード：センサーを初期化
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

  // I2Cタイムアウト設定
  Wire.setTimeOut(100);

  for (int i = 0; i < 6; i++) {
    if (!tcaSelect(i)) {
      M5.Lcd.setTextColor(RED);
      M5.Lcd.printf("Sensor %d TCA error!\n", i + 1);
      initSuccess = false;
      continue;
    }

    delay(10);

    if (!tcs.begin()) {
      M5.Lcd.setTextColor(RED);
      M5.Lcd.printf("Sensor %d not found!\n", i + 1);
      initSuccess = false;
    } else {
      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.printf("Sensor %d OK\n", i + 1);
    }

    // センサー初期化の途中でウォッチドッグをリセット
    if (i % 2 == 1) {
      feedWatchdog();
    }
  }

  if (initSuccess) {
    M5.Lcd.println("\nAll sensors ready!");
  } else {
    M5.Lcd.setTextColor(RED);
    M5.Lcd.println("\nSome sensors failed!");
    M5.Lcd.setTextColor(WHITE);
  }
#endif

  delay(2000);

  // 初回の読み取りと表示
  if (initSuccess) {
    // エラーチェック付きで初回読み取り
    bool readSuccess = true;
    readSuccess &= readColorSensor(0, sensor1);
    readSuccess &= readColorSensor(1, sensor2);
    readSuccess &= readColorSensor(2, sensor3);
    readSuccess &= readColorSensor(3, sensor4);
    readSuccess &= readColorSensor(4, sensor5);
    readSuccess &= readColorSensor(5, sensor6);

    if (!readSuccess) {
      Serial.println("Warning: Some sensors failed initial read");
    }

    updateGroupValues(); // グループ確定値を初期化
    displayColorData();
  }
}

void loop() {
  M5.update();

  // ウォッチドッグタイマーを定期的にリセット（餌やり）
  unsigned long currentTime = millis();
  if (currentTime - lastWatchdogFeed >= watchdogFeedInterval) {
    feedWatchdog();
    lastWatchdogFeed = currentTime;
  }

  if (networkConfigMode) {
    // ネットワーク設定モード時のボタン操作
    if (M5.BtnC.wasPressed()) {
      // 設定モードを抜ける
      networkConfigMode = false;
      displayColorData();
    }

    if (M5.BtnB.wasPressed()) {
      // 選択したプリセットを適用して保存
      applyNetworkPreset(selectedPreset);
      saveNetworkPreset();
      networkConfigMode = false;

      // センサー画面に戻る前に少し待つ
      delay(1000);

      // 通常画面に戻る
      displayColorData();
    }

    if (M5.BtnA.wasPressed()) {
      // 次のプリセットへ（循環）
      selectedPreset = (selectedPreset + 1) % 4;
      displayNetworkConfig();
    }
  } else if (sensorCalibrationMode) {
    // センサー校正モード時のボタン操作（上下反転: A⇔C入れ替え）
    if (M5.BtnC.wasPressed()) {  // 反転後の左ボタン = 元のC
      sensorCalibrationMode = false;
      calibrationSensorIndex = 0;
      calibrationColorIndex = 0;
      displayColorData();
    }

    // ボタンC長押しで全データクリア（反転後の左ボタン = 元のC）
    if (M5.BtnC.pressedFor(2000)) {
      clearAllCalibration();
      M5.Lcd.fillScreen(BLACK);
      M5.Lcd.setTextColor(RED);
      M5.Lcd.setTextSize(2);
      M5.Lcd.setCursor(50, 100);
      M5.Lcd.println("All Data Cleared!");
      delay(2000);
      sensorCalibrationMode = false;
      displayColorData();
    }

    if (M5.BtnB.wasPressed()) {
      // 現在のセンサーから色を読み取って保存
      ColorData tempData;
      readColorSensor(calibrationSensorIndex, tempData);
      saveSensorReferenceColor(calibrationSensorIndex, calibrationColorIndex, tempData);
      // 不揮発性メモリに保存
      saveCalibrationToMemory();

      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.setCursor(0, 230);
      M5.Lcd.printf("S%d %s saved!", calibrationSensorIndex + 1, referenceColors[calibrationColorIndex].name.c_str());
      delay(1000);
      displayColorData();
    }

    if (M5.BtnA.wasPressed()) {  // 反転後の右ボタン = 元のA
      // 次の色へ、全色完了したら次のセンサーへ
      calibrationColorIndex++;
      if (calibrationColorIndex >= 6) {
        calibrationColorIndex = 0;
        calibrationSensorIndex++;
        if (calibrationSensorIndex >= 6) {
          calibrationSensorIndex = 0;
        }
      }
      displayColorData();
    }
  } else if (calibrationMode) {
    // 色校正モード時のボタン操作（上下反転: A⇔C入れ替え）
    if (M5.BtnC.wasPressed()) {  // 反転後の左ボタン = 元のC
      calibrationMode = false;
      displayColorData();
    }

    if (M5.BtnB.wasPressed()) {
      // 全センサーの値を読み取って各センサーの基準色として保存
      ColorData sensorData;
      for (int i = 0; i < 6; i++) {
        readColorSensor(i, sensorData);
        saveSensorReferenceColor(i, calibrationColorIndex, sensorData);
      }
      // 不揮発性メモリに保存
      saveCalibrationToMemory();
      M5.Lcd.setTextColor(GREEN);
      M5.Lcd.setCursor(0, 230);
      M5.Lcd.printf("All sensors %s saved!", referenceColors[calibrationColorIndex].name.c_str());
      delay(1000);
      displayColorData();
    }

    if (M5.BtnA.wasPressed()) {  // 反転後の右ボタン = 元のA
      // 次の色に移動
      calibrationColorIndex = (calibrationColorIndex + 1) % 6;
      displayColorData();
    }
  } else {
    // 通常モード時のボタン操作（上下反転: A⇔C入れ替え）
    if (M5.BtnC.wasPressed()) {  // 反転後の左ボタン = 元のC
      if (autoUpdate) {
        // 自動更新OFF → 色校正モードへ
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
      // エラーチェック付きで読み取り（失敗しても継続）
      readColorSensor(0, sensor1);
      readColorSensor(1, sensor2);
      readColorSensor(2, sensor3);
      readColorSensor(3, sensor4);
      readColorSensor(4, sensor5);
      readColorSensor(5, sensor6);
      updateGroupValues(); // グループ確定値を更新
      displayColorData();
    }

    // ボタンB長押し: ネットワーク設定モードへ
    if (M5.BtnB.pressedFor(2000)) {
      autoUpdate = false;
      networkConfigMode = true;
      selectedPreset = currentPreset; // 現在のプリセットを選択状態にする
      displayNetworkConfig();
      // 長押し後のwasPressed判定を回避するため少し待つ
      delay(500);
    }

    // ボタンA: センサー校正モード（反転後の右ボタン = 元のA）
    if (M5.BtnA.wasPressed()) {
      autoUpdate = false;
      sensorCalibrationMode = true;
      calibrationSensorIndex = 0;
      calibrationColorIndex = 0;
      displayColorData();
    }
  }

  // 自動更新処理
  if (autoUpdate) {
    unsigned long currentTime = millis();
    if (currentTime - lastUpdateTime >= updateInterval) {
      // エラーチェック付きで読み取り（失敗しても継続）
      readColorSensor(0, sensor1);
      readColorSensor(1, sensor2);
      readColorSensor(2, sensor3);
      readColorSensor(3, sensor4);
      readColorSensor(4, sensor5);
      readColorSensor(5, sensor6);
      updateGroupValues(); // グループ確定値を更新
      displayColorData();
      lastUpdateTime = currentTime;
    }
  }

  // UDP定期送信
  if (ethernetEnabled) {
    unsigned long currentTime = millis();
    if (currentTime - lastUdpSendTime >= udpSendInterval) {
      sendUdpStatus();
      lastUdpSendTime = currentTime;
    }
    // Ethernetリンク維持（頻繁に呼ぶとブロッキングの原因になるため5秒ごとに制限）
    if (currentTime - lastEthernetMaintainTime >= ethernetMaintainInterval) {
      Ethernet.maintain();
      lastEthernetMaintainTime = currentTime;
    }
  }

  delay(10);
}