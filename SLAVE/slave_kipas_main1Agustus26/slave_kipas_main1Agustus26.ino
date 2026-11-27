// ============================================================
// PROGRAM SLAVE KIPAS - MAIN TAB
// Callback ringan + proses berat dipindah ke loop() (anti-WDT-reset)
// ============================================================
#include <esp_now.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "esp_system.h"

#define PIN_KIPAS 2

const int pwmFreq = 5000;
const int pwmResolution = 8;

typedef struct struct_pesan {
  uint8_t  kecepatan_kipas; 
  uint8_t  kecerahan_lampu; 
  uint16_t target_kelvin;
} struct_pesan;

struct_pesan dataTerima;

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

const int JUMLAH_TITIK_KALIBRASI = 7;
int tabelPersen[JUMLAH_TITIK_KALIBRASI] = {0, 50, 60, 70, 80, 90, 100};
float tabelRPM[JUMLAH_TITIK_KALIBRASI]  = {0, 475, 742, 904, 1125, 1361, 1522};

// --- FLAG untuk pola callback ringan ---
volatile bool adaDataMasuk = false;
struct_pesan dataTerimaBuffer;

float estimasiRPM(int persen);
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len);
void cekInputSerial();
void kirimStatusKeMaster(uint8_t nilaiAktual);

void setup() {
  Serial.begin(115200);

  alasanReset = (uint8_t) esp_reset_reason();

  Serial.println("Sistem Slave Kipas - Callback Ringan Siap");
  Serial.printf("Alasan reset terakhir: %d (1=POWERON 3=SW 4=BROWNOUT 6=WDT 12=PANIC)\n", alasanReset);
  Serial.println("Ketik angka 0-100 lalu Enter untuk manual, atau ketik AUTO untuk kembali otomatis.");

  ledcAttach(PIN_KIPAS, pwmFreq, pwmResolution);
  ledcWrite(PIN_KIPAS, 0);

  WiFi.mode(WIFI_STA);
  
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
  // Proses DATA KONTROL KIPAS (dipindah dari callback ke sini)
  // ------------------------------------------------------------
  if (adaDataMasuk) {
    adaDataMasuk = false;

    if (!modeManual) {
      waktuTerakhirTerima = millis();

      ledcWrite(PIN_KIPAS, dataTerimaBuffer.kecepatan_kipas);
      kirimStatusKeMaster(dataTerimaBuffer.kecepatan_kipas);

      int persentaseKipas = map(dataTerimaBuffer.kecepatan_kipas, 0, 255, 0, 100);
      float estimasiRpmSekarang = estimasiRPM(persentaseKipas);

      Serial.printf("[CHANNEL %d LOCKED] Kipas: %d/255 (%d%%) | Estimasi RPM: %.0f\n",
                    channelSekarang, dataTerimaBuffer.kecepatan_kipas, persentaseKipas, estimasiRpmSekarang);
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

float estimasiRPM(int persen) {
  if (persen <= tabelPersen[0]) return tabelRPM[0];
  if (persen >= tabelPersen[JUMLAH_TITIK_KALIBRASI - 1]) return tabelRPM[JUMLAH_TITIK_KALIBRASI - 1];

  for (int i = 0; i < JUMLAH_TITIK_KALIBRASI - 1; i++) {
    int p1 = tabelPersen[i];
    int p2 = tabelPersen[i + 1];
    if (persen >= p1 && persen <= p2) {
      float r1 = tabelRPM[i];
      float r2 = tabelRPM[i + 1];
      float proporsi = (float)(persen - p1) / (float)(p2 - p1);
      return r1 + proporsi * (r2 - r1);
    }
  }
  return 0;
}

// ============================================================
// CALLBACK RINGAN: hanya memcpy + set flag
// ============================================================
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len) {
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
          Serial.println(">> [OTOMATIS] Kipas kembali dikendalikan Master");
        } else {
          int persen = inputSerial.toInt();

          if (persen < 0) persen = 0;
          if (persen > 100) persen = 100;

          int nilaiPWM = map(persen, 0, 100, 0, 255);

          ledcWrite(PIN_KIPAS, nilaiPWM);
          modeManual = true;
          kirimStatusKeMaster(nilaiPWM);

          float estimasiRpmSekarang = estimasiRPM(persen);

          Serial.printf(">> [MANUAL] Set Kipas: %d%% -> PWM: %d/255 | Estimasi RPM: %.0f\n",
                        persen, nilaiPWM, estimasiRpmSekarang);
        }

        inputSerial = "";
      }
    } else {
      inputSerial += c;
    }
  }
}