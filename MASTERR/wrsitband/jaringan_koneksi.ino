// ============================================================
// FUNGSI: reconnectMqtt
// Berfungsi untuk mencoba melakukan sambungan ulang (reconnect) ke broker MQTT HiveMQ Cloud
// ============================================================
bool reconnectMqtt() {
  Serial.println("Mencoba reconnect ke HiveMQ Cloud...");
  
  // Melakukan koneksi ke broker MQTT menggunakan ID klien, username, dan password
  if (client.connect(mqtt_client_id, mqtt_username, mqtt_password)) {
    Serial.println("MQTT CONNECTED!");
    return true; // Mengembalikan nilai true jika koneksi berhasil
  }
  return false;    // Mengembalikan nilai false jika koneksi gagal
}

// ============================================================
// FUNGSI: jagaKoneksiJaringan
// Fungsi yang dipanggil di loop() utama untuk memantau dan menjaga agar koneksi WiFi dan MQTT tetap stabil
// ============================================================
void jagaKoneksiJaringan() {
  unsigned long now = millis(); // Mengambil nilai waktu sistem saat ini

  // Memeriksa apakah status WiFi terputus
  if (WiFi.status() != WL_CONNECTED) {
    // Coba lakukan rekoneksi WiFi setiap jeda 5 detik (5000ms) sekali agar tidak membebani sistem
    if (now - lastWifiAttempt > 5000) {
      lastWifiAttempt = now;
      WiFi.reconnect(); // Perintah otomatis untuk menyambungkan kembali WiFi
    }
    return; // Menghentikan proses fungsi lain jika WiFi sedang tidak terhubung
  }
  
  // Jika WiFi sudah terhubung, tetapi klien MQTT terputus
  if (!client.connected()) {
    // Coba lakukan rekoneksi MQTT setiap jeda 5 detik (5000ms) sekali
    if (now - lastMqttAttempt > 5000) {
      lastMqttAttempt = now;
      reconnectMqtt(); // Memanggil fungsi untuk menyambungkan kembali ke broker MQTT
    }
  }
}