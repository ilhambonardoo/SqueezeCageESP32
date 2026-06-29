#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include "HX711.h"
#include <WiFi.h>

#include <Firebase_ESP_Client.h>
#include <addons/TokenHelper.h>
#include <addons/RTDBHelper.h>

#define TFT_CS   5
#define TFT_RST  4
#define TFT_DC   2
#define TFT_MOSI 23
#define TFT_MISO 19
#define TFT_SCK  18
Adafruit_ILI9341 tft = Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_RST);

GFXcanvas16 canvas(185, 155);

#define HX1_DOUT 21
#define HX1_SCK  22
#define HX2_DOUT 26
#define HX2_SCK  27

HX711 scale1;
HX711 scale2;

const float CALIBRATION_FACTOR_1 = 42050.0;
const float CALIBRATION_FACTOR_2 = 40400.0;

#define BTN_UP   32
#define BTN_DOWN 33
#define BTN_OK   14
#define BTN_BACK 25

#define COLOR_AMBER_BASE  0xDC60 
#define COLOR_AMBER_DARK  0xBBE0 
#define COLOR_AMBER_LIGHT 0xFEE0  
#define COLOR_RED_ALERT   0xD000  
#define COLOR_WIFI_BLUE   0x03EF    
#define COLOR_WHITE       0xFFFF

#define FIREBASE_HOST "https://squeeze-........." 
#define FIREBASE_AUTH "uXv......................"                                         

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

unsigned long prevFirebaseMillis = 0;
const long firebaseInterval = 1500; 

float lastSentTotalWeight = -999.0;

bool isNightMode = false;
uint16_t BG_COLOR;
uint16_t TEXT_COLOR;
uint16_t PANEL_BG;
uint16_t BORDER_COLOR;
uint16_t SHADOW_COLOR;

enum MenuState { MAIN_SCREEN, DEB_SCREEN };
MenuState currentScreen = MAIN_SCREEN;

int currentMenuIndex = 0; 
bool isLocked = false;
bool isKg = true; 

float weight1 = 0.0, weight2 = 0.0, totalWeight = 0.0;
float lockedWeight = 0.0;
long raw1 = 0, raw2 = 0;
float lastDisplayedWeight = -999.9; 

unsigned long prevWeightMillis = 0;
const long weightInterval = 180; 
unsigned long prevWifiMillis = 0;
const long wifiInterval = 3000;
bool lastWifiStatus = false;

bool lastUpState = HIGH;
bool lastDownState = HIGH;
bool lastOkState = HIGH;
bool lastBackState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 50; 

unsigned long comboPressedMillis = 0;
bool isComboPressed = false;

void applyThemeColors();
void showWelcomeAnimation();
void drawMainLayout();
void handleButtons();
void readScalesNonBlocking();
void updateWeightDisplay();
void updateDebugDisplay();
void drawWifiIcon(bool connected);
void drawSidebarMenu();
void drawDebugLayout();

void setup() {
  Serial.begin(115200);

  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_OK, INPUT_PULLUP);
  pinMode(BTN_BACK, INPUT_PULLUP);

  applyThemeColors();

  tft.begin();
  tft.setRotation(1); 
  
  showWelcomeAnimation();

  scale1.begin(HX1_DOUT, HX1_SCK);
  scale1.set_scale(CALIBRATION_FACTOR_1);
  
  scale2.begin(HX2_DOUT, HX2_SCK);
  scale2.set_scale(CALIBRATION_FACTOR_2);

  unsigned long tareStart = millis();
  while(millis() - tareStart < 1000) { 
    if(scale1.is_ready() && scale2.is_ready()) break;
  }
  if(scale1.is_ready()) scale1.tare();
  if(scale2.is_ready()) scale2.tare();

  WiFi.mode(WIFI_STA);
  WiFi.begin("TNK", "dombagemuk"); 
  
  config.host = FIREBASE_HOST;
  config.signer.tokens.legacy_token = FIREBASE_AUTH; 
  
  Firebase.reconnectWiFi(true);
  Firebase.begin(&config, &auth);

  drawMainLayout();
}

void loop() {
  handleButtons();

  unsigned long currentMillis = millis();

  if (currentMillis - prevWeightMillis >= weightInterval) {
    prevWeightMillis = currentMillis;
    readScalesNonBlocking();
    
    if (currentScreen == MAIN_SCREEN) {
      updateWeightDisplay();
    } else if (currentScreen == DEB_SCREEN) {
      updateDebugDisplay();
    }
  }

  if (currentMillis - prevWifiMillis >= wifiInterval) {
    prevWifiMillis = currentMillis;
    bool currentWifiStatus = (WiFi.status() == WL_CONNECTED);
    if (currentWifiStatus != lastWifiStatus) {
      lastWifiStatus = currentWifiStatus;
      drawWifiIcon(lastWifiStatus);
    }
  }

  if (currentMillis - prevFirebaseMillis >= firebaseInterval) {
    prevFirebaseMillis = currentMillis;

    if (WiFi.status() == WL_CONNECTED && Firebase.ready()) {
      float currentDataToSend = isLocked ? lockedWeight : totalWeight;
      
      if (abs(lastSentTotalWeight - currentDataToSend) > 0.1) {
        if (Firebase.RTDB.setFloat(&fbdo, "/timbangan/total_berat", currentDataToSend)) {
          Serial.println("Firebase Terupdate! Berat: " + String(currentDataToSend));
          lastSentTotalWeight = currentDataToSend;
        } else {
          Serial.print("Gagal kirim: ");
          Serial.println(fbdo.errorReason());
        }
        Firebase.RTDB.setBool(&fbdo, "/timbangan/is_locked", isLocked);
      }
    }
  }
}

void applyThemeColors() {
  if (isNightMode) {
    BG_COLOR     = 0x10A2; 
    PANEL_BG     = 0x2104; 
    BORDER_COLOR = 0x4208; 
    TEXT_COLOR   = 0xF7BE; 
    SHADOW_COLOR = 0x0000;  
  } else {
    BG_COLOR     = 0xFEFA; 
    PANEL_BG     = 0xFFFF; 
    BORDER_COLOR = 0xFEC0; 
    TEXT_COLOR   = 0x2104; 
    SHADOW_COLOR = 0xE650; 
  }
}

void readScalesNonBlocking() {
  if (scale1.is_ready()) {
    weight1 = scale1.get_units(1); raw1 = scale1.get_value(1);
    if (weight1 < 0.05) weight1 = 0.0; 
  }
  if (scale2.is_ready()) {
    weight2 = scale2.get_units(1); raw2 = scale2.get_value(1);
    if (weight2 < 0.05) weight2 = 0.0;
  }
  totalWeight = weight1 + weight2;
}

void handleButtons() {
  bool readingUp   = digitalRead(BTN_UP);   bool readingDown = digitalRead(BTN_DOWN);
  bool readingOk   = digitalRead(BTN_OK);   bool readingBack = digitalRead(BTN_BACK);

  if (readingOk == LOW && readingBack == LOW) {
    if (!isComboPressed) { comboPressedMillis = millis(); isComboPressed = true; } 
    else if (millis() - comboPressedMillis >= 3000) { 
      isComboPressed = false; 
      if (currentScreen == MAIN_SCREEN) { currentScreen = DEB_SCREEN; drawDebugLayout(); }
      delay(500); return;
    }
  } else { isComboPressed = false; }

  if ((millis() - lastDebounceTime) > debounceDelay) {
    if (readingUp == LOW && lastUpState == HIGH) {
      lastDebounceTime = millis();
      if (currentScreen == MAIN_SCREEN) { currentMenuIndex = (currentMenuIndex == 0) ? 3 : currentMenuIndex - 1; drawSidebarMenu(); }
    }
    if (readingDown == LOW && lastDownState == HIGH) {
      lastDebounceTime = millis();
      if (currentScreen == MAIN_SCREEN) { currentMenuIndex = (currentMenuIndex == 3) ? 0 : currentMenuIndex + 1; drawSidebarMenu(); }
    }
    if (readingOk == LOW && lastOkState == HIGH && readingBack == HIGH) { 
      lastDebounceTime = millis();
      if (currentScreen == MAIN_SCREEN) {
        if (currentMenuIndex == 0) { isLocked = !isLocked; if (isLocked) lockedWeight = totalWeight; drawSidebarMenu(); lastDisplayedWeight = -999.0; updateWeightDisplay(); } 
        else if (currentMenuIndex == 1) { 
          tft.fillRoundRect(15, 65, 185, 155, 12, PANEL_BG); tft.setCursor(35, 135); tft.setTextColor(COLOR_RED_ALERT); tft.setTextSize(2); tft.print("RESET ZERO...");
          if(scale1.is_ready()) scale1.tare(); if(scale2.is_ready()) scale2.tare();
          isLocked = false; lastDisplayedWeight = -999.0; drawMainLayout();
        } 
        else if (currentMenuIndex == 2) { isKg = !isKg; drawSidebarMenu(); lastDisplayedWeight = -999.0; updateWeightDisplay(); }
        else if (currentMenuIndex == 3) { isNightMode = !isNightMode; applyThemeColors(); lastDisplayedWeight = -999.0; drawMainLayout(); }
      }
    }
    if (readingBack == LOW && lastBackState == HIGH && readingOk == HIGH) { 
      lastDebounceTime = millis(); if (currentScreen == DEB_SCREEN) { currentScreen = MAIN_SCREEN; lastDisplayedWeight = -999.0; drawMainLayout(); }
    }
  }
  lastUpState = readingUp; lastDownState = readingDown; lastOkState = readingOk; lastBackState = readingBack;
}

void showWelcomeAnimation() {
  tft.fillScreen(COLOR_AMBER_DARK);
  tft.fillRoundRect(110, 30, 100, 70, 30, COLOR_WHITE);       
  tft.fillRoundRect(125, 55, 70, 55, 25, 0xD6BA);           
  tft.fillCircle(115, 55, 10, 0xD6BA); tft.fillCircle(205, 55, 10, 0xD6BA);                                            
  tft.fillCircle(145, 75, 4, 0x2104);  tft.fillCircle(175, 75, 4, 0x2104);                                               

  tft.setTextColor(COLOR_WHITE); tft.setTextSize(3); tft.setCursor(55, 135); tft.print("SQUEEZE CAGE");
  tft.setTextSize(1); tft.setTextColor(COLOR_AMBER_LIGHT); tft.setCursor(95, 165); tft.print("LIVESTOCK SMART SCALE");
  tft.drawRoundRect(50, 195, 220, 14, 7, COLOR_AMBER_LIGHT);
  for (int i = 0; i <= 214; i += 2) {
    tft.fillRoundRect(53, 198, i, 8, 4, COLOR_WHITE);
    if (i < 40) delay(25); else if (i < 160) delay(8); else delay(18);                
  }
  delay(200);
}

void drawMainLayout() {
  tft.fillScreen(BG_COLOR); tft.fillRect(0, 0, 320, 45, COLOR_AMBER_DARK);
  tft.setCursor(15, 15); tft.setTextColor(COLOR_WHITE); tft.setTextSize(2); tft.print("SQUEEZE CAGE");
  tft.drawFastVLine(215, 45, 195, BORDER_COLOR);
  tft.fillRoundRect(10, 54, 195, 176, 15, COLOR_AMBER_BASE); 
  drawWifiIcon(lastWifiStatus); drawSidebarMenu(); updateWeightDisplay();
}

void drawWifiIcon(bool connected) {
  tft.fillRect(275, 8, 35, 30, COLOR_AMBER_DARK);
  if (connected) {
    uint16_t wColor = COLOR_WIFI_BLUE;
    tft.fillCircle(292, 30, 2, wColor); tft.drawCircle(292, 30, 6, wColor); tft.drawCircle(292, 30, 11, wColor); tft.drawCircle(292, 30, 16, wColor); 
    tft.fillRect(275, 31, 35, 10, COLOR_AMBER_DARK); 
  } else {
    uint16_t wColor = BORDER_COLOR;
    tft.fillCircle(292, 30, 2, wColor); tft.drawCircle(292, 30, 6, wColor); tft.drawCircle(292, 30, 11, wColor);
    tft.fillRect(275, 31, 35, 10, COLOR_AMBER_DARK); 
    tft.drawLine(298, 24, 304, 30, COLOR_RED_ALERT); tft.drawLine(304, 24, 298, 30, COLOR_RED_ALERT);
  }
}

void drawSidebarMenu() {
  int startY = 53; int boxHeight = 31; int boxWidth = 92; int startX = 222;
  for (int i = 0; i < 4; i++) { 
    int currentY = startY + (i * (boxHeight + 11));
    if (i == currentMenuIndex) { tft.fillRoundRect(startX, currentY, boxWidth, boxHeight, 8, COLOR_AMBER_BASE); tft.setTextColor(COLOR_WHITE); } 
    else { tft.fillRoundRect(startX, currentY, boxWidth, boxHeight, 8, BORDER_COLOR); tft.fillRoundRect(startX + 2, currentY + 2, boxWidth - 4, boxHeight - 4, 6, PANEL_BG); tft.setTextColor(TEXT_COLOR); }
    tft.setTextSize(2);
    if (i == 0) { tft.setCursor(startX + 23, currentY + 8); if (isLocked) { tft.setTextColor(COLOR_RED_ALERT); tft.print("HOLD"); } else { tft.print("LOCK"); } }  
    else if (i == 1) { tft.setCursor(startX + 23, currentY + 8); tft.print("ZERO"); }  
    else if (i == 2) { tft.setCursor(startX + 34, currentY + 8); if (isKg) { tft.print("KG"); } else { tft.print("LBS"); } }
    else if (i == 3) { 
      int iconX = startX + 46; int iconY = currentY + 15;
      if (isNightMode) { tft.fillCircle(iconX, iconY, 7, 0xFD60); tft.fillCircle(iconX - 3, iconY - 2, 6, (i == currentMenuIndex) ? COLOR_AMBER_BASE : PANEL_BG); } 
      else {
        tft.fillCircle(iconX, iconY, 5, COLOR_AMBER_DARK);
        for(int h=0; h<8; h++) { float angle = h * 45 * 0.0174532925; tft.drawPixel(iconX + cos(angle)*7, iconY + sin(angle)*7, COLOR_AMBER_DARK); }
      }
    }
  }
}

void updateWeightDisplay() {
  float displayWeight = isLocked ? lockedWeight : totalWeight;
  String unitText = isKg ? " KG" : " LBS";
  if (!isKg) displayWeight = displayWeight * 2.20462;
  String weightStr = String(displayWeight, 1);

  if (displayWeight == lastDisplayedWeight) return; 
  lastDisplayedWeight = displayWeight;

  canvas.fillScreen(PANEL_BG); canvas.setTextSize(1);
  if (isLocked) { canvas.setTextColor(COLOR_RED_ALERT); canvas.setCursor(12, 10); canvas.print("[-] DATA VALUE LOCKED"); } 
  else { canvas.setTextColor(isNightMode ? COLOR_AMBER_LIGHT : COLOR_AMBER_DARK); canvas.setCursor(12, 10); canvas.print("[+] REALTIME MONITOR"); }

  int currentFontSize = 7; int charWidth = 42; int textY = 40;
  if (displayWeight >= 100.0) { currentFontSize = 5; charWidth = 30; textY = 50; }

  int numDigits = weightStr.length(); int textX = (185 - (numDigits * charWidth)) / 2;
  if(textX < 4) textX = 4; 

  canvas.setTextSize(currentFontSize);
  for(int dx = -2; dx <= 2; dx++) {
    for(int dy = -2; dy <= 2; dy++) { canvas.setTextColor(SHADOW_COLOR); canvas.setCursor(textX + dx, textY + dy); canvas.print(weightStr); }
  }
  canvas.setTextColor(isNightMode ? COLOR_AMBER_LIGHT : COLOR_AMBER_DARK); canvas.setCursor(textX, textY); canvas.print(weightStr);

  canvas.setTextSize(2); String footerText = "UNIT: " + unitText;
  canvas.fillRect(0, 120, 185, 25, isNightMode ? 0x2945 : 0xE73C); 
  canvas.setTextColor(isNightMode ? COLOR_WHITE : COLOR_AMBER_DARK); canvas.setCursor((185 - (footerText.length() * 12)) / 2, 125); canvas.print(footerText);

  tft.drawRGBBitmap(15, 59, canvas.getBuffer(), 185, 155);
}

void drawDebugLayout() {
  tft.fillScreen(0x2104); tft.drawFastHLine(0, 40, 320, 0xD6BA);
  tft.setCursor(15, 13); tft.setTextColor(COLOR_AMBER_LIGHT); tft.setTextSize(2); tft.print("FACTORY DIAGNOSTIC MODE");
  tft.drawFastHLine(10, 135, 300, 0xD6BA); tft.drawFastVLine(160, 55, 150, 0xD6BA);
  tft.setTextSize(1); tft.setTextColor(COLOR_WHITE); tft.setCursor(20, 60); tft.print("LOADCELL 1 (FRONT)"); tft.setCursor(175, 60); tft.print("LOADCELL 2 (REAR)");
  tft.setTextColor(COLOR_AMBER_LIGHT); tft.setCursor(20, 220); tft.print("Tekan [ BACK ] untuk keluar ke menu utama");
  updateDebugDisplay();
}

void updateDebugDisplay() {
  tft.fillRect(15, 80, 135, 45, 0x2104); tft.fillRect(15, 160, 135, 45, 0x2104);
  tft.fillRect(170, 80, 135, 45, 0x2104); tft.fillRect(170, 160, 135, 45, 0x2104);
  tft.setTextSize(2); tft.setTextColor(COLOR_WHITE);
  tft.setCursor(20, 85); tft.print(weight1, 2); tft.print(" Kg");
  tft.setCursor(20, 160); tft.setTextSize(1); tft.setTextColor(0xD6BA); tft.print("RAW: "); tft.setTextSize(2); tft.setTextColor(COLOR_AMBER_LIGHT); tft.print(raw1);
  tft.setTextSize(2); tft.setTextColor(COLOR_WHITE);
  tft.setCursor(175, 85); tft.print(weight2, 2); tft.print(" Kg");
  tft.setCursor(175, 160); tft.setTextSize(1); tft.setTextColor(0xD6BA); tft.print("RAW: "); tft.setTextSize(2); tft.setTextColor(COLOR_AMBER_LIGHT); tft.print(raw2);
}