// ============================================================
// PROGRAM SLAVE LAMPU CCT (BP2886+BP5936) - MAIN TAB
// Callback ringan + proses berat dipindah ke loop() (anti-WDT-reset)
// ============================================================
#include <esp_now.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "esp_system.h"

const int PIN_DRIVER_UTAMA = 6;
const int PIN_KONTROL_CCT  = 7;

const int FREKUENSI = 1000;
const int RESOLUSI  = 8;

const float KELVIN_MIN = 3000.0;
const float KELVIN_MAX = 6500.0;

int kelvinDefault = 4000;

typedef struct struct_pesan {
  uint8_t  kecepatan_kipas;
  uint8_t  kecerahan_lampu;
  uint16_t target_kelvin;
} struct_pesan;

struct_pesan dataTerima;

typedef struct struct_perintah {
  uint8_t magic;
  uint8_t cmd;
} struct_perintah;

uint8_t macMaster[] = {0x00, 0x4B, 0x12, 0x3C, 0x05, 0xC4};

typedef struct struct_status {
  uint8_t  nilai_aktual;
  bool     modeManual;
  uint32_t uptimeDetik;
  uint8_t  resetReason;
} struct_status;

struct_status statusKirim;
uint8_t alasanReset;

int channelSekarang = 1;
unsigned long waktuTerakhirTerima = 0;
bool modeManual = false;
String inputSerial = "";

// --- FLAG untuk pola callback ringan ---
// OnDataRecv() HANYA mengisi variabel ini, tidak melakukan kerja berat apapun.
// Kerja berat (nyalakan lampu, kirim status balik, print log) dieksekusi
// di loop(), supaya callback ESP-NOW selesai secepat mungkin dan tidak
// pernah memicu Watchdog Timer.
volatile bool adaDataMasuk = false;
volatile bool adaPerintahRestart = false;
struct_pesan dataTerimaBuffer;

void setLampuKelvin(int kelvin, int brightnessPercent);
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len);
void cekInputSerial();
void kirimStatusKeMaster(uint8_t nilaiAktual);

void setup() {
  Serial.begin(115200);
  delay(1000);

  alasanReset = (uint8_t) esp_reset_reason();

  Serial.println("Sistem Slave Lampu CCT (BP2886+BP5936) - Callback Ringan Siap");
  Serial.printf("Alasan reset terakhir: %d (1=POWERON 3=SW 4=BROWNOUT 6=WDT 12=PANIC)\n", alasanReset);

  WiFi.mode(WIFI_STA);
  Serial.print("MAC Address board ini: ");
  Serial.println(WiFi.macAddress());
  Serial.println("Ketik 'persen' saja (contoh 80), atau 'persen,kelvin' (contoh 80,3000) untuk manual.");
  Serial.println("Ketik AUTO untuk kembali dikendalikan master.");

  ledcAttach(PIN_DRIVER_UTAMA, FREKUENSI, RESOLUSI);
  ledcAttach(PIN_KONTROL_CCT, FREKUENSI, RESOLUSI);
  setLampuKelvin(kelvinDefault, 0);

  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(channelSekarang, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);

  if (esp_now_init() != ESP_OK) {
    Serial.println("Gagal Inisialisasi ESP-NOW");
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);

  esp_now_peer_info_t peerMaster = {};
  memcpy(peerMaster.peer_addr, macMaster, 6);
  peerMaster.channel = 0;
  peerMaster.encrypt = false;
  peerMaster.ifidx   = WIFI_IF_STA;
  esp_now_add_peer(&peerMaster);

  waktuTerakhirTerima = millis();
}

void loop() {
  cekInputSerial();

  // ------------------------------------------------------------
  // Proses PERINTAH RESTART (dipindah dari callback ke sini)
  // ------------------------------------------------------------
  if (adaPerintahRestart) {
    adaPerintahRestart = false;
    Serial.println(">> [PERINTAH MASTER] RESTART diterima, restart dalam 1 detik...");
    kirimStatusKeMaster(0);
    delay(1000);
    ESP.restart();
  }

  // ------------------------------------------------------------
  // Proses DATA KONTROL LAMPU (dipindah dari callback ke sini)
  // Callback OnDataRecv() sudah selesai jauh sebelum baris ini
  // dieksekusi, jadi task ESP-NOW tidak pernah tertahan.
  // ------------------------------------------------------------
  if (adaDataMasuk) {
    adaDataMasuk = false;

    if (!modeManual) {
      waktuTerakhirTerima = millis();

      Serial.printf("[CHANNEL %d LOCKED] ", channelSekarang);
      setLampuKelvin(dataTerimaBuffer.target_kelvin, dataTerimaBuffer.kecerahan_lampu);
      kirimStatusKeMaster(dataTerimaBuffer.kecerahan_lampu);
    }
  }

  // ------------------------------------------------------------
  // Auto-scan channel kalau tidak ada data masuk >5 detik
  // ------------------------------------------------------------
  if (!modeManual && millis() - waktuTerakhirTerima > 5000) {
    channelSekarang++;
    if (channelSekarang > 13) channelSekarang = 1;

    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(channelSekarang, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);

    Serial.printf("Sinyal Master tidak terdeteksi, mencari pada Channel %d...\n", channelSekarang);
    delay(500);
  }
}

void setLampuKelvin(int kelvin, int brightnessPercent) {
  if (kelvin < KELVIN_MIN) kelvin = KELVIN_MIN;
  if (kelvin > KELVIN_MAX) kelvin = KELVIN_MAX;
  if (brightnessPercent < 0)   brightnessPercent = 0;
  if (brightnessPercent > 100) brightnessPercent = 100;

  int pwmBrightness = round((brightnessPercent / 100.0) * 255);
  float rasioWarna = (kelvin - KELVIN_MIN) / (KELVIN_MAX - KELVIN_MIN);
  int pwmColorMix = round(rasioWarna * 255);

  ledcWrite(PIN_DRIVER_UTAMA, pwmBrightness);
  ledcWrite(PIN_KONTROL_CCT, pwmColorMix);

  Serial.printf("%d K | Brightness: %d%% | PWM Utama: %d | PWM CCT: %d\n",
                kelvin, brightnessPercent, pwmBrightness, pwmColorMix);
}

// ============================================================
// CALLBACK RINGAN: hanya memcpy + set flag, TIDAK ADA kerja berat
// (tidak ada Serial.print, tidak ada ledcWrite, tidak ada esp_now_send
// di dalam sini). Ini yang mencegah Watchdog Timer reset.
// ============================================================
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(struct_perintah)) {
    struct_perintah perintah;
    memcpy(&perintah, incomingData, sizeof(perintah));
    if (perintah.magic == 0xAA && perintah.cmd == 1) {
      adaPerintahRestart = true;
    }
    return;
  }

  if (len != sizeof(struct_pesan)) return;

  memcpy(&dataTerimaBuffer, incomingData, sizeof(dataTerimaBuffer));
  adaDataMasuk = true;
}

void cekInputSerial() {
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (inputSerial.length() > 0) {
        inputSerial.trim();
        inputSerial.toUpperCase();

        if (inputSerial == "AUTO") {
          modeManual = false;
          waktuTerakhirTerima = millis();
          Serial.println(">> [OTOMATIS] Lampu kembali dikendalikan Master");
        }
        else if (inputSerial.indexOf(',') > 0) {
          int idxKoma = inputSerial.indexOf(',');
          int persen = inputSerial.substring(0, idxKoma).toInt();
          int kelvin = inputSerial.substring(idxKoma + 1).toInt();
          modeManual = true;
          Serial.print(">> [MANUAL] ");
          setLampuKelvin(kelvin, persen);
          kirimStatusKeMaster(persen);
        }
        else {
          int persen = inputSerial.toInt();
          if (persen < 0) persen = 0;
          if (persen > 100) persen = 100;
          modeManual = true;
          Serial.print(">> [MANUAL] ");
          setLampuKelvin(kelvinDefault, persen);
          kirimStatusKeMaster(persen);
        }

        inputSerial = "";
      }
    } else {
      inputSerial += c;
    }
  }
}