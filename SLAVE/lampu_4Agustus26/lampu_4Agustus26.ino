// ============================================================
// PROGRAM SLAVE LAMPU CCT (BP2886+BP5936) - VERSI STABIL + ESP-NOW
// Base: struktur asli yang terbukti nyala aman di fitting
// Revisi: channel-tracking (fixed) supaya reconnect ESP-NOW
//         lebih cepat setelah sinyal Master sempat hilang
// ============================================================
#include <esp_now.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "esp_system.h"

// === Pin & parameter fisik (SAMA PERSIS seperti versi stabil kamu) ===
const int PIN_DRIVER_UTAMA = 6; // Menuju Kaki 7 BP2886 (Brightness)
const int PIN_KONTROL_CCT  = 7; // Menuju Kaki 6 BP5936 (Color Mix)

const int FREKUENSI = 1000;
const int RESOLUSI  = 8;

const float KELVIN_MIN = 3000.0;
const float KELVIN_MAX = 6500.0;

int kelvinDefault = 4000;

// ============================================================
// Bagian ESP-NOW (tambahan)
// ============================================================

// Struktur data paket kontrol dari Master (HARUS sama dengan Master)
typedef struct struct_pesan {
  uint8_t  kecepatan_kipas;
  uint8_t  kecerahan_lampu;
  uint16_t target_kelvin;
} struct_pesan;

struct_pesan dataTerima;

// MAC Master (untuk kirim laporan status balik)
uint8_t macMaster[] = {0x00, 0x4B, 0x12, 0x3C, 0x05, 0xC4};

// Struktur laporan status balik ke Master (HARUS sama persis dengan Master)
typedef struct struct_status {
  uint8_t  nilai_aktual;
  bool     modeManual;
  uint32_t uptimeDetik;
  uint8_t  resetReason;
} struct_status;

struct_status statusKirim;
uint8_t alasanReset;

int channelSekarang = 1;
int channelTerakhirBerhasil = 1;
bool sudahCobaChannelTerakhir = false;
unsigned long waktuTerakhirTerima = 0;
bool modeManual = false;
String inputSerial = "";

const unsigned long TIMEOUT_HILANG_SINYAL = 8000;
const int DELAY_PER_CHANNEL = 200;

void setLampuKelvin(int kelvin, int brightnessPercent);
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len);
void cekInputSerial();
void kirimStatusKeMaster(uint8_t nilaiAktual);

// ============================================================
// FUNGSI SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(1000);

  alasanReset = (uint8_t) esp_reset_reason();

  Serial.println("=================================================");
  Serial.println("    SLAVE LAMPU CCT (ESP32-C3) + ESP-NOW STABIL   ");
  Serial.println("=================================================");
  Serial.printf("Alasan reset terakhir: %d (1=POWERON 3=SW 4=BROWNOUT 6=WDT 12=PANIC)\n", alasanReset);

  ledcAttach(PIN_DRIVER_UTAMA, FREKUENSI, RESOLUSI);
  ledcAttach(PIN_KONTROL_CCT, FREKUENSI, RESOLUSI);

  setLampuKelvin(kelvinDefault, 0);

  WiFi.mode(WIFI_STA);
  Serial.print("MAC Address board ini: ");
  Serial.println(WiFi.macAddress());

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

  Serial.println("Menunggu data dari Master...");
  Serial.println("-------------------------------------------------");
}

// ============================================================
// FUNGSI LOOP
// ============================================================
void loop() {
  cekInputSerial();

  if (!modeManual && millis() - waktuTerakhirTerima > TIMEOUT_HILANG_SINYAL) {

    if (!sudahCobaChannelTerakhir) {
      channelSekarang = channelTerakhirBerhasil;
      sudahCobaChannelTerakhir = true;

      esp_wifi_set_promiscuous(true);
      esp_wifi_set_channel(channelSekarang, WIFI_SECOND_CHAN_NONE);
      esp_wifi_set_promiscuous(false);

      Serial.printf("Sinyal Master hilang, mencoba channel terakhir (%d) dulu...\n", channelSekarang);
      delay(DELAY_PER_CHANNEL * 3);
    } else {
      channelSekarang++;
      if (channelSekarang > 13) channelSekarang = 1;

      esp_wifi_set_promiscuous(true);
      esp_wifi_set_channel(channelSekarang, WIFI_SECOND_CHAN_NONE);
      esp_wifi_set_promiscuous(false);

      Serial.printf("Menyisir Channel %d...\n", channelSekarang);
      delay(DELAY_PER_CHANNEL);
    }
  }
}

// ============================================================
// FUNGSI MENGATUR KELVIN DAN KECERAHAN LAMPU (SAMA PERSIS)
// ============================================================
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

  Serial.printf("%d K\t| %d%%\t\t| %d\t\t| %d\n",
                kelvin, brightnessPercent, pwmBrightness, pwmColorMix);
}

// ============================================================
// FUNGSI PENERIMA DATA ESP-NOW
// ============================================================
void OnDataRecv(const esp_now_recv_info_t * esp_now_info, const uint8_t *incomingData, int len) {
  if (len != sizeof(struct_pesan)) return;
  if (modeManual) return;

  waktuTerakhirTerima = millis();
  channelTerakhirBerhasil = channelSekarang;
  sudahCobaChannelTerakhir = false;

  memcpy(&dataTerima, incomingData, sizeof(dataTerima));

  Serial.printf("[CHANNEL %d LOCKED] ", channelSekarang);

  setLampuKelvin(dataTerima.target_kelvin, dataTerima.kecerahan_lampu);

  kirimStatusKeMaster(dataTerima.kecerahan_lampu);
}

// ============================================================
// FUNGSI KIRIM STATUS BALIK KE MASTER
// ============================================================
void kirimStatusKeMaster(uint8_t nilaiAktual) {
  statusKirim.nilai_aktual = nilaiAktual;
  statusKirim.modeManual   = modeManual;
  statusKirim.uptimeDetik  = millis() / 1000;
  statusKirim.resetReason  = alasanReset;
  esp_now_send(macMaster, (uint8_t *) &statusKirim, sizeof(statusKirim));
}

// ============================================================
// FUNGSI CEK INPUT SERIAL (kontrol manual via Serial Monitor)
// ============================================================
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