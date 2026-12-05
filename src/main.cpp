
#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>
#include <RadioLib.h>
#include "TinyGPSPlus.h"
#include <Wire.h>
//#include <QMC5883L.h>
#include "mbedtls/aes.h"
#include "crypto.h"
#include "iostream"
#include "sstream"
#include "string"
#include <Adafruit_Sensor.h>
#include <Adafruit_BNO055.h>
#include <utility/imumaths.h>
#include <Preferences.h>
#include "theme.h"


//#define QMC5883P_ADDR 0x2C 

#define COMPASS_SDA 17
#define COMPASS_SCL 18

#define LORA_NSS   8
#define LORA_SCK   9
#define LORA_MOSI  10
#define LORA_MISO  11
#define LORA_RST   12
#define LORA_BUSY  13
#define LORA_DIO1  14

//reading battery voltage
#define VBAT_READ  1   //ADC1_CH0, reads the battery voltage
#define ADC_CTRL   37  //Enables the voltage-divider circuit before reading


#define GNSS_RX 33   //MCU receives GPS data here
#define GNSS_TX 34   //MCU sends commands to GPS here (rarely used)

#define watchBtn 4

constexpr uint8_t VEXT_CTRL = 3;
constexpr uint8_t TFT_BL    = 21;
constexpr uint8_t TFT_CS    = 38;
constexpr uint8_t TFT_DC    = 40;
constexpr uint8_t TFT_RST   = 39;
constexpr uint8_t TFT_MOSI  = 42;
constexpr uint8_t TFT_SCLK  = 41;

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);
SX1262 radio = new Module(LORA_NSS, LORA_DIO1, LORA_RST, LORA_BUSY);
HardwareSerial gpsSerial(1);
TinyGPSPlus gps;

//compass object
Adafruit_BNO055 bno = Adafruit_BNO055(55, 0x29); //actually 29

// Display dimensions used to position the header and radar UI.
constexpr int16_t SCREEN_WIDTH = 160;
constexpr int16_t SCREEN_HEIGHT = 80;

// Increase RADAR_RADIUS to enlarge the compass circle; keep it at 28 or less to fit this display.
constexpr int16_t RADAR_RADIUS = 28;
// These coordinates keep the radar centered below the top status row.
constexpr int16_t RADAR_CENTER_X = SCREEN_WIDTH / 2;
constexpr int16_t RADAR_CENTER_Y = 42;
// Shorten this value to leave a gap between the pointer tip and the radar circle.
constexpr int16_t RADAR_POINTER_LENGTH = RADAR_RADIUS - 2;
// Compensates for the compass sensor facing backward relative to the watch; adjust if its mounting differs.
constexpr float COMPASS_MOUNTING_OFFSET_DEGREES = 0;
// Position and size of the compact direction/status label beside the radar.
constexpr int16_t DIRECTION_X = 2;
constexpr int16_t DIRECTION_Y = 24;
constexpr int16_t DIRECTION_WIDTH = 44;
constexpr int16_t DIRECTION_HEIGHT = 10;
// Position and size of the small receive-age indicator in the lower-left corner.
constexpr int16_t RX_STATUS_X = 2;
constexpr int16_t RX_STATUS_Y = 72;
constexpr int16_t RX_STATUS_WIDTH = 44;
constexpr int16_t RX_STATUS_HEIGHT = 8;

//each board name
#define DEVICE_NAME "NodeA"

volatile bool receivedFlag = false;
void onReceive() { receivedFlag = true; }
volatile bool transmitDoneFlag = false;
bool transmitting = false;
void onTransmitDone() { transmitDoneFlag = true; }

void startListening() {
  radio.setPacketReceivedAction(onReceive);
  int16_t state = radio.startReceive();
  if (state != RADIOLIB_ERR_NONE) {
    Serial.print("Radio receive start failed, code: ");
    Serial.println(state);
  }
}

unsigned long lastSend = 0;
unsigned long lastReceivedMillis = 0;
unsigned long down_time = 0; // Seconds since the most recent valid packet, shown in the small RX indicator.
const unsigned long sendInterval = 5000; //time between each transmission (in milliseconds)
const unsigned long calibration_time = 30000;

bool compass_found = false;
bool lightThemeEnabled = false;
bool themeRedrawPending = false;
ThemeColors activeTheme = DARK_THEME;
String lastDirection;


void setup() {
  //for random to be actually random 
  randomSeed(esp_random());
  
  Serial.begin(115200);
  delay(1000);
  
  //Power up display
  pinMode(VEXT_CTRL, OUTPUT);
  digitalWrite(VEXT_CTRL, HIGH);
  delay(100);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  delay(100);

  gpsSerial.begin(115200, SERIAL_8N1, GNSS_RX, GNSS_TX);

  Wire.begin(COMPASS_SDA, COMPASS_SCL);
  delay(1000);

  pinMode(watchBtn, INPUT_PULLUP);

  Serial.println("Initializing BNO055...");

  

  delay(1000);

  Serial.println("I2C Scanner starting...");


  unsigned long calibrationStart = millis();


  Serial.println("Initializing TFT");
  tft.initR(INITR_MINI160x80_PLUGIN);
  tft.invertDisplay(false);
  tft.setRotation(1);
  tft.fillScreen(activeTheme.backgroundColor);
  tft.setTextSize(1);
  tft.setCursor(5, 0);
  tft.setTextColor(activeTheme.textColor);
  tft.println(DEVICE_NAME);

  //Radio ---
  Serial.println("Initializing radio");
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
  int state = radio.begin(915.0);
  if (state != RADIOLIB_ERR_NONE) {
    Serial.print("Radio init failed, code: ");
    Serial.println(state);
    tft.setCursor(5, 20);
    tft.setTextColor(ST77XX_RED);
    tft.println("Radio FAIL");
    while (true) delay(1000);
  }

  startListening();

  // Run once in setup(), after your Wire/crypto init:
  uint8_t testNonce[16];
  generateNonce(testNonce);
  uint8_t testBuf[32];
  String testPayload = "TestNode:43.123456:-79.123456";
  uint8_t nonceForEncrypt[16];
  uint8_t nonceForDecrypt[16];

  memcpy(nonceForEncrypt, testNonce, 16);
  memcpy(nonceForDecrypt, testNonce, 16);


  memcpy(testBuf, testPayload.c_str(), testPayload.length());
  
  aesCtrCrypt(testBuf, testPayload.length(), nonceForEncrypt);
  aesCtrCrypt(testBuf, testPayload.length(), nonceForDecrypt);
  
  testBuf[testPayload.length()] = '\0';
  Serial.print("Round-trip result: ");
  Serial.println(String((char*)testBuf));

  
}

//other player infos
struct Player {
  String name;
  double lat;
  double lng;
};

void PlayerID() {
}

Player handleReceivedData(const String& str) {
  Player player;
  player.name = "Unknown";
  player.lat = 0.0;
  player.lng = 0.0;

  int firstColon = str.indexOf(':');
  if (firstColon < 0) {
    return player;
  }

  player.name = str.substring(0, firstColon);

  int secondColon = str.indexOf(':', firstColon + 1);
  String latStr = (secondColon > firstColon)
      ? str.substring(firstColon + 1, secondColon)
      : str.substring(firstColon + 1);
  player.lat = latStr.toFloat();

  if (secondColon > firstColon) {
    player.lng = str.substring(secondColon + 1).toFloat();
  }

  return player;
}


char hexDigit(uint8_t value) {
  return value < 10 ? ('0' + value) : ('A' + value - 10);
}

String encodeHex(const uint8_t* data, size_t len) {
  String encoded;
  encoded.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    encoded += hexDigit(data[i] >> 4);
    encoded += hexDigit(data[i] & 0x0F);
  }
  return encoded;
}

int8_t hexValue(char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  return -1;
}

bool decodeHex(const String& encoded, uint8_t* data, size_t capacity, size_t& len) {
  if ((encoded.length() % 2) != 0 || encoded.length() / 2 > capacity) {
    return false;
  }

  len = encoded.length() / 2;
  for (size_t i = 0; i < len; i++) {
    int8_t high = hexValue(encoded[i * 2]);
    int8_t low = hexValue(encoded[i * 2 + 1]);
    if (high < 0 || low < 0) return false;
    data[i] = (high << 4) | low;
  }
  return true;
}

bool isValidPayload(const String& payload) {
  int firstColon = payload.indexOf(':');
  int secondColon = payload.indexOf(':', firstColon + 1);
  return firstColon > 0
      && secondColon > firstColon + 1
      && secondColon < static_cast<int>(payload.length()) - 1
      && payload.indexOf(':', secondColon + 1) < 0;
}

void drawDirectionLabel(const String& direction, const ThemeColors& colors) {
  // Keep the relative direction in the left-side margin so it never covers the enlarged radar.
  tft.fillRect(DIRECTION_X, DIRECTION_Y, DIRECTION_WIDTH, DIRECTION_HEIGHT, colors.backgroundColor);
  tft.setCursor(DIRECTION_X, DIRECTION_Y);
  tft.setTextColor(colors.textColor);
  tft.print(direction);
}

void arrowDraw(double myLat, double otherLat, double myLng, double otherLng, bool error, const ThemeColors& colors) {
  lastDirection = "No GPS";
  if (gps.location.isValid() && !error) {
    double latDiff = otherLat - myLat;
    double lngDiff = otherLng - myLng;
    if (latDiff > 0.000005) {
      lastDirection = lngDiff > 0.000005 ? "NE" : "NW";
    } else if (latDiff < -0.000005) {
      lastDirection = lngDiff > 0.000005 ? "SE" : "SW";
    } else if (lngDiff > 0.000005) {
      lastDirection = "E";
    } else if (lngDiff < -0.000005) {
      lastDirection = "W";
    } else {
      lastDirection = "Same";
    }
  }

  drawDirectionLabel(lastDirection, colors);
}

int16_t xMin = 32767, xMax = -32768;
int16_t yMin = 32767, yMax = -32768;

int16_t x_offset = 0, y_offset = 0;


void northPointer(float heading, const ThemeColors& colors) {
  if (heading == -1) return;

  // heading is in degrees, but the trigonometric functions use radians.
  float angle = heading * PI / 180.0;
  angle = -angle; // Reverse the angle for clockwise rotation
  int16_t x3 = RADAR_POINTER_LENGTH * sin(angle);
  int16_t y3 = RADAR_POINTER_LENGTH * cos(angle);
  int16_t tipX = RADAR_CENTER_X + x3;
  int16_t tipY = RADAR_CENTER_Y - y3;

  // Keep the last rendered endpoint so unchanged pointer pixels are not redrawn.
  static bool pointerDrawn = false;
  static int16_t previousTipX = 0;
  static int16_t previousTipY = 0;
  static uint16_t previousBackgroundColor = 0;
  static uint16_t previousTextColor = 0;
  bool colorsChanged = previousBackgroundColor != colors.backgroundColor
      || previousTextColor != colors.textColor;
  tft.setTextSize(4);
  if (pointerDrawn && tipX == previousTipX && tipY == previousTipY && !colorsChanged) return;

  // Erase only the old pointer, then draw the new one; the circle stays untouched.
  if (pointerDrawn) {
    tft.drawLine(RADAR_CENTER_X, RADAR_CENTER_Y, previousTipX, previousTipY, colors.backgroundColor);
  }
  tft.drawLine(RADAR_CENTER_X, RADAR_CENTER_Y, tipX, tipY, colors.textColor);
  previousTipX = tipX;
  previousTipY = tipY;
  previousBackgroundColor = colors.backgroundColor;
  previousTextColor = colors.textColor;
  pointerDrawn = true;
  tft.setTextSize(1);
}

void radar_circle(float heading, const ThemeColors& colors) {
  // Draw the static radar ring once; subsequent calls update only the pointer.
  static bool circleDrawn = false;
  static uint16_t previousCircleColor = 0;
  if (!circleDrawn || previousCircleColor != colors.textColor) {
    tft.drawCircle(RADAR_CENTER_X, RADAR_CENTER_Y, RADAR_RADIUS, colors.textColor);
    circleDrawn = true;
    previousCircleColor = colors.textColor;
  }

  northPointer(heading, colors);
}

void toggleTheme() {
  lightThemeEnabled = !lightThemeEnabled;
  activeTheme = lightThemeEnabled ? LIGHT_THEME : DARK_THEME;

  tft.fillScreen(activeTheme.backgroundColor);
  tft.setTextSize(1);
  tft.setCursor(5, 0);
  tft.setTextColor(activeTheme.textColor);
  tft.println(DEVICE_NAME);
  drawDirectionLabel(lastDirection, activeTheme);

  themeRedrawPending = true;
  Serial.println(lightThemeEnabled ? "Light theme enabled." : "Dark theme enabled.");
}

bool cal_compass = false;
bool calibration_saved = false;

bool loadCompassCalibration() {
  Preferences preferences;
  if (!preferences.begin("bno055", true)) {
    Serial.println("Could not open NVS for BNO055 calibration.");
    return false;
  }

  if (preferences.getBytesLength("offsets") != sizeof(adafruit_bno055_offsets_t)) {
    preferences.end();
    Serial.println("No saved BNO055 calibration; calibrating sensor.");
    return false;
  }

  adafruit_bno055_offsets_t offsets;
  size_t bytesRead = preferences.getBytes("offsets", &offsets, sizeof(offsets));
  preferences.end();

  if (bytesRead != sizeof(offsets)) {
    Serial.println("Could not read saved BNO055 calibration.");
    return false;
  }

  bno.setSensorOffsets(offsets);
  Serial.println("Restored BNO055 calibration from ESP32 NVS.");
  return true;
}

bool saveCompassCalibration() {
  adafruit_bno055_offsets_t offsets;
  if (!bno.getSensorOffsets(offsets)) {
    Serial.println("Could not read fully calibrated BNO055 offsets.");
    return false;
  }

  Preferences preferences;
  if (!preferences.begin("bno055", false)) {
    Serial.println("Could not open NVS to save BNO055 calibration.");
    return false;
  }

  size_t bytesWritten = preferences.putBytes("offsets", &offsets, sizeof(offsets));
  preferences.end();

  if (bytesWritten != sizeof(offsets)) {
    Serial.println("Could not save BNO055 calibration to ESP32 NVS.");
    return false;
  }

  Serial.println("Saved BNO055 calibration to ESP32 NVS.");
  return true;
}

bool clearSavedCompassCalibration() {
  Preferences preferences;
  if (!preferences.begin("bno055", false)) {
    Serial.println("Could not open NVS to clear BNO055 calibration.");
    return false;
  }

  bool removed = !preferences.isKey("offsets") || preferences.remove("offsets");
  preferences.end();

  if (!removed) {
    Serial.println("Could not clear saved BNO055 calibration.");
    return false;
  }

  return true;
}

void find_compass(){ 
  if (!bno.begin()) {
        Serial.println("BNO055 NOT FOUND!");
        compass_found = false;
        cal_compass = false;
        calibration_saved = false;
    } else {
      compass_found = true;
        Serial.println("BNO055 FOUND!");
        Serial.println("Calibrate: hold still for gyro, move through several orientations for accel, then slowly rotate/figure-eight for magnetometer.");
        cal_compass = loadCompassCalibration();
        calibration_saved = cal_compass;
    }
}

void updateCompassCalibration(){
  uint8_t system, gyro, accel, mag;
  bno.getCalibration(&system, &gyro, &accel, &mag);

  static uint8_t previousSystem = 255;
  static uint8_t previousGyro = 255;
  static uint8_t previousAccel = 255;
  static uint8_t previousMag = 255;

  if (system != previousSystem || gyro != previousGyro ||
      accel != previousAccel || mag != previousMag) {
    Serial.printf("BNO055 calibration S:%u G:%u A:%u M:%u (0-3)\n", system, gyro, accel, mag);
    previousSystem = system;
    previousGyro = gyro;
    previousAccel = accel;
    previousMag = mag;
  }

  if (system == 3 && gyro == 3 && accel == 3 && mag == 3) {
    if (!cal_compass) {
      Serial.println("BNO055 calibration complete.");
      cal_compass = true;
    }
  }
}


float get_heading(){
  sensors_event_t event; 
  bno.getEvent(&event);
  
  float heading = event.orientation.x;
  
  Serial.print("Heading: ");
  Serial.println(heading);
  return heading;
}

const unsigned long HOLD_TIME_MS = 2000; // 2 seconds hold threshold

unsigned long pressStartTime = 0;
bool isPressing = false;
bool holdTriggered = false;


void loop(){

  int buttonState = digitalRead(watchBtn); //1 when not pressed, 0 when pressed

  if (transmitting && transmitDoneFlag) {
    transmitDoneFlag = false;
    int16_t state = radio.finishTransmit();
    transmitting = false;
    if (state != RADIOLIB_ERR_NONE) {
      Serial.print("Radio transmit finish failed, code: ");
      Serial.println(state);
    }
    startListening();
  }


  if (buttonState == LOW && !isPressing) {
    isPressing = true;
    pressStartTime = millis();
    holdTriggered = false;
  }


  if(!compass_found){
    find_compass();
  }

  if(compass_found){
    if (!cal_compass) {
      updateCompassCalibration();
    }
    if (cal_compass && !calibration_saved) {
      calibration_saved = saveCompassCalibration();
    }
    if (buttonState == LOW && isPressing && !holdTriggered &&
        millis() - pressStartTime >= HOLD_TIME_MS) {
      holdTriggered = true;
      Serial.println("Button held for 2 seconds; restarting compass calibration.");
      if (clearSavedCompassCalibration()) {
        cal_compass = false;
        calibration_saved = false;
        find_compass();
      }
    }
  }

  if (buttonState == HIGH && isPressing) {
    isPressing = false;

    //Check if it was just a short press
    if (!holdTriggered && (millis() - pressStartTime > 50)) { // 50ms debounce
      Serial.println("Short press detected!");
      toggleTheme();
    }
  }


  if(cal_compass == true){
    static unsigned long lastCompassCheck = 0;
    if (millis() - lastCompassCheck > 50) { 
      lastCompassCheck = millis();

      if (compass_found) {
        float heading = get_heading();
        // Correct only the radar bearing; Serial continues to show the raw sensor heading.
        float radarHeading = heading + COMPASS_MOUNTING_OFFSET_DEGREES;
        if (radarHeading >= 360.0f) radarHeading -= 360.0f;
        radar_circle(radarHeading, activeTheme);
      }
    
    }
  }


  //delay(3000);

  down_time = (millis() - lastReceivedMillis) / 1000;

  // Redraw the RX label only when its displayed state or age changes.
  const bool hasReceivedPacket = lastReceivedMillis != 0;
  static bool rxStatusDrawn = false;
  static bool displayedHasReceivedPacket = false;
  static unsigned long displayedRxAge = 0;
  if (themeRedrawPending || !rxStatusDrawn || hasReceivedPacket != displayedHasReceivedPacket ||
      (hasReceivedPacket && down_time != displayedRxAge)) {
    tft.fillRect(RX_STATUS_X, RX_STATUS_Y, RX_STATUS_WIDTH, RX_STATUS_HEIGHT, activeTheme.backgroundColor);
    tft.setCursor(RX_STATUS_X, RX_STATUS_Y);
    tft.setTextColor(activeTheme.textColor);
    if (hasReceivedPacket) {
      tft.print("RX ");
      tft.print(down_time);
      tft.print("s");
    } else {
      tft.print("RX --");
    }
    displayedHasReceivedPacket = hasReceivedPacket;
    displayedRxAge = down_time;
    rxStatusDrawn = true;
  }

  if (receivedFlag) {
    receivedFlag = false;
    String packet;
    int state = radio.readData(packet);
    if (state == RADIOLIB_ERR_NONE) {
      int separator = packet.indexOf(':');
      uint8_t nonce[16];
      uint8_t encrypted[65];
      size_t nonceLength = 0;
      size_t encryptedLength = 0;
      bool validPacket = separator > 0
          && decodeHex(packet.substring(0, separator), nonce, sizeof(nonce), nonceLength)
          && nonceLength == sizeof(nonce)
          && decodeHex(packet.substring(separator + 1), encrypted, sizeof(encrypted) - 1, encryptedLength)
          && encryptedLength > 0;

      if (validPacket) {
        aesCtrCrypt(encrypted, encryptedLength, nonce);
        encrypted[encryptedLength] = '\0';
        String str = String((char*)encrypted);
        if (!isValidPayload(str)) {
          Serial.println("Decrypt failed; check that both devices use the same teamKey");
        } else {
          lastReceivedMillis = millis();

          if (gps.location.isValid()) {
            Player player = handleReceivedData(str);
            Serial.print("Received from: " + player.name + " | " + String(player.lat, 6) + ", " + String(player.lng, 6));
            arrowDraw(gps.location.lat(), player.lat, gps.location.lng(), player.lng, false, activeTheme);
          } else {
            arrowDraw(0.0, 0.0, 0.0, 0.0, true, activeTheme);
          }
        }
      }
    }
    startListening(); //go back to listening
  }

  while (gpsSerial.available() > 0) {
    gps.encode(gpsSerial.read());
  }

  //SAT DEBUG AND INFO
  static unsigned long lastSatDisplay = 0;
  if (themeRedrawPending || millis() - lastSatDisplay > 1000) {
    lastSatDisplay = millis();

    int satCount = gps.satellites.value();
    bool hasFix = gps.location.isValid();

    // Compact satellite/fix indicator; edit this label to change the top-right status text.
    String satStr = "S:" + String(satCount) + (hasFix ? "+" : "-");

    int16_t x1, y1;
    uint16_t textW, textH;
    tft.setTextSize(1);
    tft.getTextBounds(satStr, 0, 0, &x1, &y1, &textW, &textH);

    int satX = SCREEN_WIDTH - textW - 3; // Right-align the satellite indicator in the top row.
    int satY = 0;
    tft.fillRect(satX - 2, satY, textW + 4, textH + 2, activeTheme.backgroundColor);

    tft.setCursor(satX, satY);


    tft.setTextColor(hasFix ? ST77XX_GREEN : ST77XX_RED);
    tft.println(satStr);
  }
  themeRedrawPending = false;

  //Periodically transmit
  if (!transmitting && !receivedFlag && millis() - lastSend > sendInterval) {

    lastSend = millis();


    uint8_t nonce[16];
    generateNonce(nonce);

    uint8_t nonceForTransmit[16];
    memcpy(nonceForTransmit, nonce, 16); //save the ORIGINAL value before it gets mutated
      
    String payload = String(DEVICE_NAME) + ":" + String(gps.location.lat(), 6) + ":" + String(gps.location.lng(), 6);
      
    uint8_t buffer[64];
    size_t len = payload.length();
    memcpy(buffer, payload.c_str(), len);
    aesCtrCrypt(buffer, len, nonce); //mutates `nonce`, but that's fine now — we don't need it anymore
      
    String message = encodeHex(nonceForTransmit, sizeof(nonceForTransmit)) + ":" + encodeHex(buffer, len); // send the SAVED original

    Serial.print("Sending: ");
    Serial.println(message);
    transmitDoneFlag = false;
    radio.setPacketSentAction(onTransmitDone);
    transmitting = true;
    int16_t state = radio.startTransmit(message);
    if (state != RADIOLIB_ERR_NONE) {
      transmitting = false;
      Serial.print("Radio transmit start failed, code: ");
      Serial.println(state);
      startListening();
    }
  }
  




}
  
