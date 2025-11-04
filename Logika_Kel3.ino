#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <UniversalTelegramBot.h>

// === WiFi Multiple SSIDs ===
const char* ssid1 = "000";
const char* password1 = "11111111";

const char* ssid2 = "umrohsolomadinah.com";
const char* password2 = "081918795666";

const char* ssid3 = "kocak";
const char* password3 = "1sampai10";

// === Telegram ===
#define BOT_TOKEN "8419195782:AAGz9a4_UKI79bBGs2E-fSgkwmW29EDthgU"
#define CHAT_ID "7368465673"

WiFiClientSecure secured_client;
UniversalTelegramBot bot(BOT_TOKEN, secured_client);
unsigned long bot_lasttime = 0;
const unsigned long bot_interval = 1000;

// === MQTT ===
const char* mqtt_server = "broker.emqx.io";
const int mqtt_port = 1883;
const char* topic_status = "hydroponic/data";

WiFiClient espClient;
PubSubClient client(espClient);

// === DHT11 ===
#define DHTPIN 27
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

// === LCD ===
LiquidCrystal_I2C lcd(0x27, 16, 2);

// === DS18B20 ===
#define ONE_WIRE_BUS 26
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature ds18b20(&oneWire);

// === Analog Sensor ===
#define PH_PIN 35
#define TDS_PIN 34

// === Relay ===
#define RELAY_PUMP 23

// === Rentang Ideal HANYA untuk TDS ===
float TDS_LOW = 260;
float TDS_HIGH = 600;

// === Variabel Global Sensor ===
float airHumidity, airTemp, waterTemp, pHValue, tdsValue;
bool pumpOn = false;

// === Buffer untuk pH dan TDS ===
#define PH_SAMPLES 34
#define TDS_SAMPLES 10
int pH_buffer_arr[PH_SAMPLES], tds_buffer_arr[TDS_SAMPLES];
int temp;

// === CORRECT pH Calibration based on YOUR measurement ===
// YOUR DATA: pH 4.0 -> ADC 2870
// Estimated: pH 7.0 -> ADC 2000
float convertPH(int adc) {
  // pH = -0.003448 * ADC + 13.896
  float ph = (-0.003448 * adc) + 13.896;
  
  // Limit pH to reasonable range
  if (ph < 0) ph = 0;
  if (ph > 14) ph = 14;
  
  return ph;
}

// === CORRECT TDS Calibration based on YOUR measurement ===
// YOUR DATA: ADC 2318 -> 600 ppm
// Chart data: ADC 1962 -> 625 ppm
float convertTDS(int adc) {
  // ppm = -0.0702 * ADC + 762.8
  float tds = (-0.0702 * adc) + 762.8;
  
  if (tds < 0) tds = 0;
  return tds;
}

// === Setup WiFi dengan multiple SSID ===
void setupWiFi() {
  Serial.println("Mencoba menghubungkan ke WiFi...");
  
  // Coba SSID pertama
  Serial.print("Mencoba SSID 1: ");
  Serial.println(ssid1);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid1, password1);

  unsigned long startAttemptTime = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
    delay(500);
    Serial.print(".");
  }

  // Jika SSID pertama gagal, coba SSID kedua
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("\n❌ Gagal ke SSID 1, mencoba SSID 2...");
    Serial.print("Mencoba SSID 2: ");
    Serial.println(ssid2);
    WiFi.begin(ssid2, password2);
    
    startAttemptTime = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
      delay(500);
      Serial.print(".");
    }
  }

  // Jika SSID kedua gagal, coba SSID ketiga
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("\n❌ Gagal ke SSID 2, mencoba SSID 3...");
    Serial.print("Mencoba SSID 3: ");
    Serial.println(ssid3);
    WiFi.begin(ssid3, password3);
    
    startAttemptTime = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
      delay(500);
      Serial.print(".");
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi terhubung!");
    Serial.print("SSID: ");
    Serial.println(WiFi.SSID());
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n❌ Gagal terhubung ke semua WiFi.");
  }
}

// === MQTT reconnect ===
void reconnectMQTT() {
  if (WiFi.status() != WL_CONNECTED) return;
  while (!client.connected()) {
    Serial.print("Menyambungkan ke MQTT...");
    if (client.connect("ESP32Hydroponic")) {
      Serial.println("berhasil!");
    } else {
      Serial.print("gagal, rc=");
      Serial.print(client.state());
      Serial.println(" coba lagi dalam 3 detik...");
      delay(3000);
    }
  }
}

// === Kirim Telegram ===
void sendTelegram(String message) {
  if (WiFi.status() == WL_CONNECTED)
    bot.sendMessage(CHAT_ID, message, "");
}

// === Baca pH dengan metode sorting ===
float bacaPH() {
  unsigned long int avgval;
  
  // 1. Ambil 34 sampel
  for (int i = 0; i < PH_SAMPLES; i++) {
    pH_buffer_arr[i] = analogRead(PH_PIN);
    delay(30);
  }

  // 2. Urutkan data (ascending)
  for (int i = 0; i < PH_SAMPLES - 1; i++) {
    for (int j = i + 1; j < PH_SAMPLES; j++) {
      if (pH_buffer_arr[i] > pH_buffer_arr[j]) {
        temp = pH_buffer_arr[i];
        pH_buffer_arr[i] = pH_buffer_arr[j];
        pH_buffer_arr[j] = temp;
      }
    }
  }

  // 3. Ambil rata-rata dari 30 nilai tengah
  avgval = 0;
  for (int i = 2; i < 32; i++) {
    avgval += pH_buffer_arr[i];
  }
  avgval = avgval / 30;

  // 4. Hitung pH menggunakan kalibrasi YANG BENAR
  float ph = convertPH(avgval);

  Serial.print("pH ADC avg: ");
  Serial.print(avgval);
  Serial.print(" | pH: ");
  Serial.println(ph, 2);

  return ph;
}

// === Baca TDS dengan metode sorting ===
float bacaTDS() {
  unsigned long int avgval;
  
  // Ambil 10 sampel
  for (int i = 0; i < TDS_SAMPLES; i++) {
    tds_buffer_arr[i] = analogRead(TDS_PIN);
    delay(30);
  }

  // Urutkan
  for (int i = 0; i < TDS_SAMPLES - 1; i++) {
    for (int j = i + 1; j < TDS_SAMPLES; j++) {
      if (tds_buffer_arr[i] > tds_buffer_arr[j]) {
        temp = tds_buffer_arr[i];
        tds_buffer_arr[i] = tds_buffer_arr[j];
        tds_buffer_arr[j] = temp;
      }
    }
  }

  // Ambil rata-rata 6 nilai tengah
  avgval = 0;
  for (int i = 2; i < 8; i++) {
    avgval += tds_buffer_arr[i];
  }
  avgval = avgval / 6;

  // Hitung TDS
  float tds = convertTDS(avgval);

  Serial.print("TDS ADC avg: ");
  Serial.print(avgval);
  Serial.print(" | TDS: ");
  Serial.print(tds, 2);
  Serial.println(" ppm");

  return tds;
}

// === Baca Sensor ===
void bacaSensor() {
  // Baca DHT11
  airHumidity = dht.readHumidity();
  airTemp = dht.readTemperature();

  // Baca DS18B20
  ds18b20.requestTemperatures();
  waterTemp = ds18b20.getTempCByIndex(0);

  // Baca pH (monitoring only) dan TDS (control)
  pHValue = bacaPH();
  tdsValue = bacaTDS();
}

// === Update LCD ===
void updateLCD() {
  lcd.clear();
  lcd.setCursor(0,0);
  lcd.print("pH:");
  lcd.print(pHValue,1);
  lcd.print(" TDS:");
  lcd.print(tdsValue,0);
  lcd.setCursor(0,1);
  lcd.print(pumpOn ? "Pompa:ON " : "Pompa:OFF");
  lcd.print("T:");
  lcd.print(waterTemp,0);
  lcd.print((char)223);
  lcd.print("C");
}

// === Kontrol Pompa HANYA berdasarkan TDS ===
void kontrolPompa() {
  // Pompa NYALA jika TDS terlalu rendah
  if (tdsValue < TDS_LOW && !pumpOn) {
    digitalWrite(RELAY_PUMP, HIGH);
    pumpOn = true;
    sendTelegram("⚠ Pompa HIDUP — Nutrisi rendah (" + String(tdsValue, 0) + " ppm)");
  } 
  // Pompa MATI jika TDS sudah cukup
  else if (tdsValue >= TDS_HIGH && pumpOn) {
    digitalWrite(RELAY_PUMP, LOW);
    pumpOn = false;
    sendTelegram("✅ Pompa MATI — Nutrisi cukup (" + String(tdsValue, 0) + " ppm)");
  }
}

// === Handle Telegram Messages ===
void handleNewMessages(int numNewMessages) {
  for (int i = 0; i < numNewMessages; i++) {
    String chat_id = String(bot.messages[i].chat_id);
    String text = bot.messages[i].text;

    if(text == "/start") {
      String welcome = "Selamat datang di sistem IoT Hidroponik! 🌱\n\n";
      welcome += "Sistem kontrol OTOMATIS berdasarkan TDS/PPM:\n";
      welcome += "• Pompa ON: TDS < 260 ppm\n";
      welcome += "• Pompa OFF: TDS ≥ 600 ppm\n";
      welcome += "• pH untuk monitoring saja\n\n";
      welcome += "Perintah tersedia:\n";
      welcome += "/info - Info koneksi\n";
      welcome += "/suhu - Suhu & kelembapan\n";
      welcome += "/TDS - TDS air (PPM)\n";
      welcome += "/PH - pH air\n";
      welcome += "/suhu_air - Suhu air\n";
      welcome += "/relay - Kontrol pompa manual\n";
      welcome += "/status - Lihat semua status";
      bot.sendMessage(chat_id,welcome,"");
    } 
    else if(text == "/relay") {
      if(!pumpOn) {
        digitalWrite(RELAY_PUMP,HIGH);
        pumpOn = true;
        bot.sendMessage(chat_id,"⚙ Pompa manual: ON",""); 
      } else {
        digitalWrite(RELAY_PUMP,LOW);
        pumpOn = false;
        bot.sendMessage(chat_id,"⚙ Pompa manual: OFF",""); 
      }
    } 
    else if(text == "/info") {
      String info = "📡 Status koneksi:\n";
      info += "WiFi: " + String(WiFi.status() == WL_CONNECTED ? "Terhubung" : "Tidak terhubung") + "\n";
      info += "SSID: " + WiFi.SSID() + "\n";
      info += "IP: " + WiFi.localIP().toString();
      bot.sendMessage(chat_id, info, "");
    }
    else if(text == "/suhu") {
      String msg = "🌡 Suhu & kelembapan (DHT11):\n";
      msg += "Suhu udara: " + String(airTemp) + "°C\n";
      msg += "Kelembapan: " + String(airHumidity) + "%";
      bot.sendMessage(chat_id, msg, "");
    }
    else if(text == "/TDS") {
      bot.sendMessage(chat_id, "📏 TDS air: " + String(tdsValue) + " ppm", "");
    }
    else if(text == "/PH") {
      bot.sendMessage(chat_id, "💧 pH air: " + String(pHValue) + " (monitoring only)", "");
    }
    else if(text == "/suhu_air") {
      bot.sendMessage(chat_id, "🌊 Suhu air: " + String(waterTemp) + "°C", "");
    }
    else if(text == "/status") {
      String status = "📊 Status sistem:\n";
      status += "TDS: " + String(tdsValue) + " ppm\n";
      status += "pH: " + String(pHValue) + " (monitoring)\n";
      status += "Suhu air: " + String(waterTemp) + "°C\n";
      status += "Pompa: " + String(pumpOn ? "ON" : "OFF") + "\n";
      status += "WiFi: " + WiFi.SSID() + "\n";
      status += "Mode: " + String(pumpOn ? "Auto" : "Standby");
      bot.sendMessage(chat_id, status, "");
    }
  }
}

// === Setup ===
void setup() {
  Serial.begin(115200);
  dht.begin();
  ds18b20.begin();
  lcd.init();
  lcd.backlight();

  pinMode(RELAY_PUMP, OUTPUT);
  digitalWrite(RELAY_PUMP, LOW);

  setupWiFi();
  secured_client.setInsecure();
  client.setServer(mqtt_server,mqtt_port);

  lcd.setCursor(0,0);
  lcd.print("Sistem Hidroponik");
  lcd.setCursor(0,1);
  lcd.print("Siap...");
  delay(2000);
  lcd.clear();

  if (WiFi.status() == WL_CONNECTED) {
    sendTelegram("🌱 Sistem IoT Hidroponik aktif! Terhubung ke: " + WiFi.SSID());
  }
  
  Serial.println("🌱 Sistem Hidroponik aktif!");
  Serial.println("Kalibrasi SESUAI pengukuran Anda:");
  Serial.println("pH 4.0 -> ADC 2870");
  Serial.println("TDS 600 ppm -> ADC 2318");
}

// === Loop non-blocking ===
unsigned long lastSensorTime = 0;
const unsigned long sensorInterval = 3000;

void loop() {
  if (WiFi.status() == WL_CONNECTED && !client.connected()) reconnectMQTT();
  client.loop();

  unsigned long currentMillis = millis();

  if(currentMillis - lastSensorTime >= sensorInterval) {
    bacaSensor();
    kontrolPompa();
    updateLCD();

    // Kirim data MQTT
    StaticJsonDocument<256> doc;
    doc["airTemp"] = airTemp;
    doc["airHumidity"] = airHumidity;
    doc["waterTemp"] = waterTemp;
    doc["pH"] = pHValue;
    doc["tds"] = tdsValue;
    doc["pump"] = pumpOn ? "ON" : "OFF";

    char buffer[256];
    size_t n = serializeJson(doc,buffer);
    if(WiFi.status() == WL_CONNECTED)
      client.publish(topic_status,buffer,n);

    lastSensorTime = currentMillis;
  }

  if(WiFi.status() == WL_CONNECTED && currentMillis - bot_lasttime > bot_interval) {
    int numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    while(numNewMessages) {
      handleNewMessages(numNewMessages);
      numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    }
    bot_lasttime = currentMillis;
  }
}