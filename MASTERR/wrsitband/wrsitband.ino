// Memasukkan library yang dibutuhkan untuk WiFi, jaringan aman, I2C, MQTT, dan Sensor
#include <WiFi.h>
#include <WiFiManager.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <PubSubClient.h>
#include <MPU6050.h>
#include "MAX30105.h"
#include "heartRate.h"

// --- KONFIGURASI MQTT ---
const char* mqtt_server    = "ISI_ALAMAT_BROKER_MQTT"; // Alamat server broker MQTT
const int   mqtt_port      = 8883;      // Port MQTT aman (SSL/TLS)
const char* mqtt_username  = "ISI_USERNAME"; // Username otentikasi MQTT
const char* mqtt_password  = "ISI_PASSWORD";      // Password otentikasi MQTT
const char* mqtt_topic     = "edustress/wristband/data"; // Topik MQTT untuk pengiriman data sensor gelang
const char* mqtt_client_id = "ESP32_Wristband_01";       // ID unik klien MQTT untuk perangkat ini

WiFiClientSecure espClient;            // Membuat objek klien SSL/TLS
PubSubClient client(espClient);        // Membuat objek klien MQTT menggunakan klien aman

// --- SENSOR ---
MAX30105 particleSensor;               // Objek sensor MAX30102/MAX30105 (detak jantung & oksigen)
MPU6050 mpu;                           // Objek sensor MPU6050 (akselerometer & giroskop)
#define MPU6050_I2C_ADDR   0x68        // Alamat I2C default untuk sensor MPU6050
#define MAX30102_I2C_ADDR  0x57        // Alamat I2C default untuk sensor MAX30102
bool mpuConnected = false;             // Status koneksi sensor MPU6050
bool maxConnected = false;             // Status koneksi sensor MAX30102

// --- INDIKATOR LED ---
#define LED_BLUE_PIN 1                 // Pin GPIO 1 untuk LED indikator biru status sistem
enum SystemState {
  STATE_SENSOR_ERROR,                  // Kondisi sistem: Sensor bermasalah/tidak terdeteksi
  STATE_CONNECTING,                    // Kondisi sistem: Sedang menghubungkan ke WiFi/MQTT
  STATE_CONNECTED_SENDING              // Kondisi sistem: Terhubung dan aktif mengirim data
};
bool ledState = false;                 // Status kedipan LED saat ini (menyala/mati)

// --- BATCHING BUFFER (KARDUS MEMORI) ---
#define MAX_SAMPLES  50                // Jumlah maksimal sampel data yang ditampung sebelum dikirim sekaligus
#define SAMPLE_STR_LEN  80             // Panjang karakter maksimal untuk satu baris sampel data
#define BUFFER_SIZE  (MAX_SAMPLES * SAMPLE_STR_LEN) // Ukuran total memori buffer penampung data
char dataBuffer[BUFFER_SIZE];          // Array buffer untuk menampung data batching
int  bufferPos   = 0;                  // Posisi penulisan saat ini di dalam buffer
int  sampleCount = 0;                  // Hitungan jumlah sampel data yang sudah terkumpul

// --- TIMERS (STOPWATCH) ---
unsigned long lastSensorCheck = 0;     // Penanda waktu pemeriksaan sensor terakhir
unsigned long lastBlinkToggle = 0;     // Penanda waktu kedipan LED terakhir
unsigned long lastWifiAttempt = 0;     // Penanda waktu percobaan koneksi WiFi terakhir
unsigned long lastMqttAttempt = 0;     // Penanda waktu percobaan koneksi MQTT terakhir
unsigned long lastSensorRead  = 0;     // Penanda waktu pembacaan data sensor terakhir

// ======================================================
// FUNGSI SETUP (Jalan 1x saat nyala)
// ======================================================
void setup() {
  Serial.begin(115200);               // Memulai komunikasi serial dengan baudrate 115200
  delay(1000);
  Serial.println("\nBOOTING SYSTEM...");

  pinMode(LED_BLUE_PIN, OUTPUT);      // Mengatur pin LED biru sebagai output
  digitalWrite(LED_BLUE_PIN, LOW);    // Mematikan LED biru secara default

  Wire.begin(8, 9);                   // Memulai komunikasi I2C pada pin SDA=8 dan SCL=9
  delay(500);
  Wire.setClock(400000);              // Mengatur kecepatan I2C ke Fast Mode 400kHz (Wajib untuk sampling 100Hz)

  checkSensorsConnected();            // Memanggil fungsi pengecekan awal keberadaan sensor

  // Inisialisasi dan konfigurasi sensor MAX30102
  if (!maxConnected || !particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("MAX30102 NOT FOUND!");
    maxConnected = false;
  } else {
    particleSensor.setup();
    particleSensor.setPulseAmplitudeRed(0x1F); // Mengatur daya LED merah sensor
    particleSensor.setPulseAmplitudeIR(0x1F);  // Mengatur daya LED InfraRed sensor
  }

  // Inisialisasi dan pengujian sensor MPU6050
  mpu.initialize();
  if (!mpuConnected || !mpu.testConnection()) {
    Serial.println("MPU6050 FAILED!");
    mpuConnected = false;
  }

  // Konfigurasi WiFiManager untuk pengaturan jaringan nirkabel via Access Point
  WiFiManager wm;
  wm.setConnectTimeout(8);             // Batas waktu percobaan koneksi WiFi
  wm.setConfigPortalTimeout(120);      // Batas waktu portal konfigurasi AP aktif (2 menit)
  wm.autoConnect("EduStress-Setup", "12345678"); // Nama WiFi Setup dan password default

  espClient.setInsecure();             // Mengatur klien aman tanpa validasi sertifikat ketat
  client.setServer(mqtt_server, mqtt_port); // Mengatur alamat dan port server MQTT
  client.setBufferSize(BUFFER_SIZE + 256);   // Memperbesar ukuran buffer MQTT agar muat data batching

  Serial.println("SYSTEM READY");
}

// ======================================================
// FUNGSI LOOP (Jalan terus menerus)
// ======================================================
void loop() {
  jalankanIndikatorDanTimer();         // Menjalankan fungsi kedipan LED dan pengatur waktu
  jagaKoneksiJaringan();               // Menjaga agar koneksi WiFi dan MQTT tetap stabil/reconnect
  bacaDataSensor();                    // Membaca data dari sensor-sensor fisik
  kirimDataBatching();                 // Mengirimkan data yang terkumpul dalam buffer ke server MQTT
}