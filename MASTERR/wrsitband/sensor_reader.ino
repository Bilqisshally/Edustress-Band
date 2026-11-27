// ============================================================
// FUNGSI: checkI2CDevice
// Memeriksa apakah perangkat keras I2C dengan alamat tertentu terhubung dan merespons
// ============================================================
bool checkI2CDevice(uint8_t address) {
  Wire.beginTransmission(address); // Memulai transmisi ke alamat I2C perangkat
  return (Wire.endTransmission() == 0); // Mengembalikan true jika ada respons (kode 0 = sukses)
}

// ============================================================
// FUNGSI: checkSensorsConnected
// Memperbarui status koneksi kedua sensor (MPU6050 dan MAX30102) secara berkala
// ============================================================
void checkSensorsConnected() {
  mpuConnected = checkI2CDevice(MPU6050_I2C_ADDR); // Cek status MPU6050
  maxConnected = checkI2CDevice(MAX30102_I2C_ADDR); // Cek status MAX30102
}

// ============================================================
// FUNGSI: bacaDataSensor
// Membaca data dari sensor secara presisi tiap 10 milidetik (100Hz) dan menyimpannya ke buffer batching
// ============================================================
void bacaDataSensor() {
  unsigned long now = millis();

  // Kalau WiFi atau MQTT mati, jangan paksakan baca sensor agar mikrokontroler tidak mengalami hang
  if (WiFi.status() != WL_CONNECTED || !client.connected()) return;

  // Membaca data persis setiap 10 milidetik sekali untuk mencapai frekuensi sampling 100Hz
  if (mpuConnected && maxConnected && (now - lastSensorRead >= 10)) {
    lastSensorRead = now;

    long irValue = particleSensor.getIR(); // Membaca nilai pantulan cahaya InfraRed dari sensor detak jantung
    
    // Memastikan gelangnya benar-benar menempel di tangan (nilai IR > 30000 menandakan kulit terdeteksi)
    if (irValue > 30000) { 
      int16_t ax, ay, az, gx, gy, gz;
      mpu.getMotion6(&ax, &ay, &az, &gx, &gy, &gz); // Membaca data akselerometer dan giroskop dari MPU6050

      // Menyusun data ke dalam kardus memori (buffer batching) berformat JSON array
      if (sampleCount < MAX_SAMPLES) {
        int remaining = BUFFER_SIZE - bufferPos; // Menghitung sisa kapasitas ruang kosong pada buffer
        int written = snprintf(
          dataBuffer + bufferPos, remaining,
          // Menambahkan koma pemisah antar objek JSON jika bukan sampel pertama
          "%s{\"t\":%lu,\"ir\":%ld,\"ax\":%d,\"ay\":%d,\"az\":%d}",
          (sampleCount > 0 ? "," : ""),
          now, irValue, ax, ay, az
        );

        // Jika penulisan string ke buffer berhasil dan tidak melebihi kapasitas
        if (written > 0 && written < remaining) {
          bufferPos += written; // Geser posisi penulisan buffer
          sampleCount++;        // Tambah jumlah hitungan sampel yang terkumpul
        }
      }
    }
  }
}