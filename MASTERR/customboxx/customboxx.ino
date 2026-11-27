// ============================================================
// MASTER CUSTOMBOX SYSTEM - PURE AUTO (TANPA MANUAL)
// ============================================================
#include <esp_now.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <BH1750.h>
#include <DHT.h>
#include <driver/i2s.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <math.h>

#define DHTPIN 15
#define DHTTYPE DHT11
#define I2C_SDA 21
#define I2C_SCL 22

#define I2S_WS 13
#define I2S_SCK 14
#define I2S_SD 32
#define I2S_PORT I2S_NUM_0
#define SAMPLE_RATE   16000
#define BUFFER_LEN    512

const float REF_DB_OFFSET = 120.0;
const int32_t FULL_SCALE_24BIT = 8388607;

DHT dht(DHTPIN, DHTTYPE);
BH1750 lightMeter;

WiFiClientSecure espClient;
PubSubClient mqttClient(espClient);

const char* mqtt_server   = "ISI_ALAMAT_BROKER_HIVEMQ";
const int   mqtt_port     = 8883;
const char* mqtt_username = "ISI_USERNAME";
const char* mqtt_password = "ISI_PASSWORD";
const char* topic_environment = "edustress/environment/data";
const char* topic_control     = "edustress/fatigue/result";

String status_ai_dari_apk = "NORMAL";

#define INTERVAL_SENSOR_MS    2000   
#define INTERVAL_RECONNECT_MS 2000   

unsigned long lastSensorAt    = 0;
unsigned long lastReconnectAt = 0;

#define KIPAS_NORMAL_PERSEN   70
#define KIPAS_FATIGUE_PERSEN  90

#define LAMPU_NORMAL_PERSEN    50
#define LAMPU_FATIGUE_PERSEN   40

#define KELVIN_NORMAL         4000
#define KELVIN_FATIGUE        3000

#define AI_STATUS_TIMEOUT_MS (15UL * 60UL * 1000UL)  
unsigned long lastAiStatusAt = 0;
bool aiStatusPernahDiterima = false;

float batasNormal         = 71.4;
float marginBerisik       = 10.0;

uint8_t macSlaveKipas[]  = {0x10, 0x00, 0x3B, 0xD5, 0x7B, 0xBC};
uint8_t macSlaveLampu[]  = {0xE0, 0x72, 0xA1, 0x72, 0x39, 0xE8};

typedef struct struct_pesan {
  uint8_t  kecepatan_kipas;
  uint8_t  kecerahan_lampu;
  uint16_t target_kelvin;
} struct_pesan;

static_assert(sizeof(struct_pesan) == 4, "struct_pesan harus 4 byte - samakan dengan slave!");

struct_pesan dataKirim;
esp_now_peer_info_t peerInfo;
int32_t sampleBuffer[BUFFER_LEN];

bool peerKipasSiap = false;
bool peerLampuSiap = false;

#define NOW_MAX_RETRY     3
#define NOW_ACK_TIMEOUT   80   

volatile bool nowAckPending = false;
volatile bool nowAckOk      = false;

void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
  nowAckOk      = (status == ESP_NOW_SEND_SUCCESS);
  nowAckPending = false;
}

bool kirimKeSlave(const uint8_t *mac, const char *nama) {
  for (int attempt = 1; attempt <= NOW_MAX_RETRY; attempt++) {
    nowAckPending = true;
    nowAckOk      = false;

    esp_err_t err = esp_now_send(mac, (uint8_t *) &dataKirim, sizeof(dataKirim));

    if (err != ESP_OK) {
      nowAckPending = false;
      delay(10);
      continue;
    }

    unsigned long t0 = millis();
    while (nowAckPending && (millis() - t0) < NOW_ACK_TIMEOUT) {
      mqttClient.loop();
      delay(1);
    }

    if (nowAckOk) {
      return true;
    }

    delay(10);
  }

  return false;
}

void callbackMqtt(char* topic, byte* payload, unsigned int length) {
  if (length == 0) {
    status_ai_dari_apk = "NORMAL";
    lastAiStatusAt = millis();
    aiStatusPernahDiterima = true;
    Serial.println("[MQTT IN] Status dikosongkan APK -> kembali ke NORMAL");
    return;
  }

  char jsonBuffer[length + 1];
  memcpy(jsonBuffer, payload, length);
  jsonBuffer[length] = '\0';

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, jsonBuffer);
  if (!error) {
    if (doc["status"].is<const char*>()) {
      status_ai_dari_apk = doc["status"].as<String>();
      status_ai_dari_apk.trim();
      status_ai_dari_apk.toUpperCase();

      lastAiStatusAt = millis();
      aiStatusPernahDiterima = true;

      Serial.print("[MQTT IN] Status AI Terbaru: ");
      Serial.println(status_ai_dari_apk);
    } else {
      Serial.println("[MQTT IN] JSON valid tapi tidak ada field 'status'");
    }
  } else {
    Serial.print("[MQTT IN] Gagal parse JSON: ");
    Serial.println(error.c_str());
  }
}

void serviceMqtt() {
  if (mqttClient.connected()) return;

  if (millis() - lastReconnectAt < INTERVAL_RECONNECT_MS) return;
  lastReconnectAt = millis();

  Serial.print("Mencoba koneksi MQTT ke HiveMQ Cloud... ");

  String clientId = "ESP32_CustomBox_" + WiFi.macAddress();
  clientId.replace(":", "");

  if (mqttClient.connect(clientId.c_str(), mqtt_username, mqtt_password)) {
    Serial.println("TERHUBUNG!");

    if (mqttClient.subscribe(topic_control)) {
      Serial.print("Subscribed ke: ");
      Serial.println(topic_control);
    } else {
      Serial.print("SUBSCRIBE DITOLAK untuk topic: ");
      Serial.println(topic_control);
    }
  } else {
    Serial.print("Gagal, rc=");
    Serial.print(mqttClient.state());
    Serial.println(" (retry otomatis)");
  }
}

void setupI2S() {
  const i2s_config_t i2s_config = {
    .mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_STAND_I2S),
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 4,
    .dma_buf_len = BUFFER_LEN,
    .use_apll = false,
    .tx_desc_auto_clear = false,
    .fixed_mclk = 0
  };

  const i2s_pin_config_t pin_config = {
    .bck_io_num = I2S_SCK,
    .ws_io_num = I2S_WS,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = I2S_SD
  };
  i2s_driver_install(I2S_PORT, &i2s_config, 0, NULL);
  i2s_set_pin(I2S_PORT, &pin_config);
  i2s_zero_dma_buffer(I2S_PORT);
}

float bacaDbSPL() {
  size_t bytesRead = 0;
  esp_err_t err = i2s_read(I2S_PORT, sampleBuffer, sizeof(sampleBuffer),
                           &bytesRead, pdMS_TO_TICKS(100));
  if (err != ESP_OK) return 0.0;

  int samplesRead = bytesRead / sizeof(int32_t);
  if (samplesRead == 0) return 0.0;

  static int32_t sampleMentah[BUFFER_LEN];
  double sumRata = 0.0;
  for (int i = 0; i < samplesRead; i++) {
    sampleMentah[i] = sampleBuffer[i] >> 8;
    sumRata += sampleMentah[i];
  }
  double dcOffset = sumRata / samplesRead;

  double sumSquares = 0.0;
  for (int i = 0; i < samplesRead; i++) {
    double sampleBersih = sampleMentah[i] - dcOffset;
    sumSquares += sampleBersih * sampleBersih;
  }

  double rms = sqrt(sumSquares / samplesRead);
  if (rms < 1.0) rms = 1.0;

  float dbFS = 20.0 * log10(rms / (double)FULL_SCALE_24BIT);
  float dbSPL = dbFS + REF_DB_OFFSET;
  if (dbSPL < 0) dbSPL = 0;
  return dbSPL;
}

String getRekomendasiBising(float dbSPL) {
  float batasBerisik = batasNormal + marginBerisik;
  if (dbSPL > batasBerisik) {
    return "Lingkungan bising, coba dengarkan musik yang menenangkan dan gunakan headphone.";
  }
  return "";
}

String getRekomendasiIstirahat(String status) {
  if (status == "DIGITAL FATIGUE") {
    return "Istirahat dulu 12-15 menit sampai kondisi kembali NORMAL.";
  }
  return "";
}

void setup() {
  Serial.begin(115200);

  pinMode(2, OUTPUT);
  digitalWrite(2, LOW);

  dht.begin();
  Wire.begin(I2C_SDA, I2C_SCL);
  lightMeter.begin();
  setupI2S();

  WiFi.mode(WIFI_STA);
  WiFiManager wm;
  wm.setConnectTimeout(8);
  wm.setConfigPortalTimeout(120);
  wm.autoConnect("ControlBox_Setup", "12345678");

  espClient.setInsecure();
  mqttClient.setServer(mqtt_server, mqtt_port);
  mqttClient.setCallback(callbackMqtt);
  mqttClient.setBufferSize(1024);

  esp_err_t nowErr = esp_now_init();
  if (nowErr != ESP_OK) {
    Serial.printf("!! esp_now_init GAGAL: %s\n", esp_err_to_name(nowErr));
  }
  esp_now_register_send_cb(OnDataSent);

  peerInfo.channel = 0;
  peerInfo.encrypt = false;
  peerInfo.ifidx   = WIFI_IF_STA;

  memcpy(peerInfo.peer_addr, macSlaveKipas, 6);
  nowErr = esp_now_add_peer(&peerInfo);
  peerKipasSiap = (nowErr == ESP_OK);

  memcpy(peerInfo.peer_addr, macSlaveLampu, 6);
  nowErr = esp_now_add_peer(&peerInfo);
  peerLampuSiap = (nowErr == ESP_OK);

  Serial.println();
  Serial.println("============ MASTER CUSTOMBOX SIAP (PURE AUTO) ============");
  Serial.println("===========================================================");
}

void loop() {
  serviceMqtt();
  mqttClient.loop();

  // Status AI kedaluwarsa -> default aman NORMAL
  if (aiStatusPernahDiterima
      && status_ai_dari_apk != "NORMAL"
      && (millis() - lastAiStatusAt) >= AI_STATUS_TIMEOUT_MS) {
    Serial.printf("[SAFETY] Tidak ada status AI selama %lu menit -> reset ke NORMAL\n",
                  AI_STATUS_TIMEOUT_MS / 60000UL);
    status_ai_dari_apk = "NORMAL";
    lastAiStatusAt = millis();
  }

  if (millis() - lastSensorAt < INTERVAL_SENSOR_MS) return;
  lastSensorAt = millis();

  float t = dht.readTemperature();
  if (isnan(t)) t = 25.0;
  float lux = lightMeter.readLightLevel();
  if (isnan(lux) || lux < 0) lux = 200;
  float dbSPL = bacaDbSPL();

  int pwmKipas = 0;
  int persentaseLampu = 0;
  int targetKelvin = KELVIN_NORMAL;

  // Pure otomatis dari status AI APK
  if (status_ai_dari_apk == "DIGITAL FATIGUE") {
    pwmKipas = map(KIPAS_FATIGUE_PERSEN, 0, 100, 0, 255);
    persentaseLampu = LAMPU_FATIGUE_PERSEN;
    targetKelvin = KELVIN_FATIGUE;
  } else {
    pwmKipas = map(KIPAS_NORMAL_PERSEN, 0, 100, 0, 255);
    persentaseLampu = LAMPU_NORMAL_PERSEN;
    targetKelvin = KELVIN_NORMAL;
  }

  dataKirim.kecepatan_kipas = pwmKipas;
  dataKirim.kecerahan_lampu = persentaseLampu;
  dataKirim.target_kelvin   = targetKelvin;

  String rekBising     = getRekomendasiBising(dbSPL);
  String rekIstirahat  = getRekomendasiIstirahat(status_ai_dari_apk);

  bool okKipas = kirimKeSlave(macSlaveKipas, "KIPAS");
  bool okLampu = kirimKeSlave(macSlaveLampu, "LAMPU");

  // ---- OUTPUT SERIAL YANG DISEDERHANAKAN ----
  Serial.println("------------------------------------------------");
  Serial.printf("[MODE AUTO] Status AI: %s | Bising: %.1f dB | MQTT: %s\n", 
                status_ai_dari_apk.c_str(), 
                dbSPL, 
                mqttClient.connected() ? "OK" : "TERPUTUS");

  if (okKipas) {
    Serial.printf("[OUTPUT] Slave 1 (Kipas) : Sukses Terkirim | PWM %d/255 (AUTO)\n", 
                  dataKirim.kecepatan_kipas);
  } else {
    Serial.printf("[OUTPUT] Slave 1 (Kipas) : Gagal Terkirim  | (Slave Tidak Ditemukan/Mati)\n");
  }

  if (okLampu) {
    Serial.printf("         Slave 2 (Lampu) : Sukses Terkirim | Kecerahan %d%%, %d K (AUTO)\n", 
                  dataKirim.kecerahan_lampu, dataKirim.target_kelvin);
  } else {
    Serial.printf("         Slave 2 (Lampu) : Gagal Terkirim  | (Slave Tidak Ditemukan/Mati)\n");
  }

  if (rekBising.length() > 0)    Serial.println("[REKOMENDASI] " + rekBising);
  if (rekIstirahat.length() > 0) Serial.println("[REKOMENDASI] " + rekIstirahat);
  // ---------------------------------------------

  JsonDocument docKeApk;
  docKeApk["suhu"] = t;
  docKeApk["cahaya"] = lux;
  docKeApk["kebisingan_db"] = dbSPL;
  docKeApk["pwmKipas"] = pwmKipas;
  docKeApk["persentaseLampu"] = persentaseLampu;
  docKeApk["targetKelvin"] = targetKelvin;
  docKeApk["rekomendasi_bising"] = rekBising;
  docKeApk["rekomendasi_istirahat"] = rekIstirahat;
  docKeApk["slaveKipasOk"] = okKipas;
  docKeApk["slaveLampuOk"] = okLampu;
  docKeApk["kipasOnline"] = okKipas;
  docKeApk["lampuOnline"] = okLampu;

  char bufferMqtt[1024];
  size_t panjang = serializeJson(docKeApk, bufferMqtt, sizeof(bufferMqtt));

  if (panjang >= sizeof(bufferMqtt) - 1) {
    Serial.printf("   -> [MQTT OUT] JSON TERPOTONG (%u byte)\n", (unsigned)panjang);
  } else if (!mqttClient.publish(topic_environment, bufferMqtt)) {
    Serial.printf("   -> [MQTT OUT] publish GAGAL\n");
  }
}