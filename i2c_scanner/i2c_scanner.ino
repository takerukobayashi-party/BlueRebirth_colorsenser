#include <M5Stack.h>
#include <Wire.h>

// TCA9548A I2Cマルチプレクサのアドレス
#define TCAADDR 0x70

// TCA9548Aのチャンネルを選択する関数
void tcaSelect(uint8_t channel) {
  if (channel > 7) return;

  Wire.beginTransmission(TCAADDR);
  Wire.write(1 << channel);
  Wire.endTransmission();
}

void setup() {
  M5.begin();
  M5.Power.begin();

  // I2C初期化（Port A: SDA=21, SCL=22）
  Wire.begin(21, 22);
  Wire.setClock(100000); // 100kHz

  M5.Lcd.fillScreen(BLACK);
  M5.Lcd.setTextColor(WHITE);
  M5.Lcd.setTextSize(1);
  M5.Lcd.setCursor(0, 0);

  M5.Lcd.println("I2C Scanner for M5Stack Hub");
  M5.Lcd.println("============================");

  // まず、マルチプレクサなしでスキャン
  M5.Lcd.println("\nDirect I2C scan:");
  scanI2C();

  // TCA9548Aが存在するか確認
  Wire.beginTransmission(TCAADDR);
  byte error = Wire.endTransmission();

  if (error == 0) {
    M5.Lcd.println("\nTCA9548A found at 0x70!");
    M5.Lcd.println("Scanning each channel:");

    // 各チャンネルをスキャン
    for (uint8_t ch = 0; ch < 8; ch++) {
      M5.Lcd.printf("\n--- Channel %d ---\n", ch);
      tcaSelect(ch);
      delay(10);
      scanI2C();
    }
  } else {
    M5.Lcd.println("\nTCA9548A not found.");
    M5.Lcd.println("Hub may use direct connection.");
  }

  M5.Lcd.println("\nPress any button to rescan");
}

void scanI2C() {
  byte error, address;
  int nDevices = 0;

  for (address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    error = Wire.endTransmission();

    if (error == 0) {
      M5.Lcd.printf("Device at 0x%02X", address);

      // 既知のデバイスを識別
      if (address == 0x29) {
        M5.Lcd.print(" (TCS34725)");
      } else if (address == 0x70) {
        M5.Lcd.print(" (TCA9548A)");
      }

      M5.Lcd.println();
      nDevices++;
    }
  }

  if (nDevices == 0) {
    M5.Lcd.println("No devices found");
  } else {
    M5.Lcd.printf("Found %d device(s)\n", nDevices);
  }
}

void loop() {
  M5.update();

  if (M5.BtnA.wasPressed() || M5.BtnB.wasPressed() || M5.BtnC.wasPressed()) {
    M5.Lcd.fillScreen(BLACK);
    M5.Lcd.setCursor(0, 0);
    M5.Lcd.println("I2C Scanner for M5Stack Hub");
    M5.Lcd.println("============================");

    M5.Lcd.println("\nDirect I2C scan:");
    scanI2C();

    Wire.beginTransmission(TCAADDR);
    byte error = Wire.endTransmission();

    if (error == 0) {
      M5.Lcd.println("\nTCA9548A found!");

      for (uint8_t ch = 0; ch < 8; ch++) {
        M5.Lcd.printf("\n--- Channel %d ---\n", ch);
        tcaSelect(ch);
        delay(10);
        scanI2C();
      }
    }

    M5.Lcd.println("\nPress any button to rescan");
  }

  delay(10);
}