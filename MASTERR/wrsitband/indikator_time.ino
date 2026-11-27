// ============================================================
// FUNGSI: getCurrentState
// Menentukan status sistem saat ini berdasarkan kondisi sensor dan jaringan
// ============================================================
SystemState getCurrentState() {
  // Jika salah satu sensor (MPU6050 atau MAX30102) terputus, kembalikan status error sensor
  if (!mpuConnected || !maxConnected) return STATE_SENSOR_ERROR;
  
  // Jika WiFi belum terhubung atau klien MQTT terputus, kembalikan status sedang menghubungkan
  if (WiFi.status() != WL_CONNECTED || !client.connected()) return STATE_CONNECTING;
  
  // Jika semua perangkat sensor dan jaringan normal, kembalikan status terhubung dan mengirim data
  return STATE_CONNECTED_SENDING;
}

// ============================================================
// FUNGSI: updateLedIndicator
// Mengatur perilaku LED indikator (menyala terus atau berkedip) berdasarkan status sistem
// ============================================================
void updateLedIndicator() {
  SystemState state = getCurrentState(); // Dapatkan status sistem saat ini

  // Kalau sudah connect & sending -> LED nyala solid, tidak usah proses blink
  if (state == STATE_CONNECTED_SENDING) {
    if (!ledState) {              // Hanya set sekali agar tidak melakukan digitalWrite terus-menerus di tiap loop
      ledState = true;
      digitalWrite(LED_BLUE_PIN, LOW);   // LOW = nyala (karena menggunakan logika active-low)
    }
    return;
  }

  // Untuk state lain (error / connecting), lakukan kedip (blink) sesuai interval waktu
  int blinkInterval;
  switch (state) {
    case STATE_SENSOR_ERROR: blinkInterval = 150;  break;  // Kedip cepat (150ms) = masalah komunikasi sensor
    case STATE_CONNECTING:   blinkInterval = 1000; break;  // Kedip tiap 1 detik (1000ms) = sedang mencoba connect jaringan
    default:                 blinkInterval = 1000; break;
  }

  unsigned long now = millis();
  // Memeriksa apakah sudah waktunya mengubah status kedip LED berdasarkan interval
  if (now - lastBlinkToggle >= (unsigned long)blinkInterval) {
    lastBlinkToggle = now;
    ledState = !ledState;
    digitalWrite(LED_BLUE_PIN, ledState ? LOW : HIGH);  // LOW = nyala, HIGH = mati
  }
}

// ============================================================
// FUNGSI: jalankanIndikatorDanTimer
// Fungsi pembungkus (wrapper) yang dipanggil di loop() utama untuk penjadwalan berkala
// ============================================================
void jalankanIndikatorDanTimer() {
  unsigned long now = millis();

  // Tiap 2 detik (2000ms), cek secara berkala apakah ada kabel sensor yang copot
  if (now - lastSensorCheck >= 2000) {
    lastSensorCheck = now;
    checkSensorsConnected();
  }

  // Memanggil fungsi untuk memperbarui pola kedip lampu indikator LED
  updateLedIndicator();
}