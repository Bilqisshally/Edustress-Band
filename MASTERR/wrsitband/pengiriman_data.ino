// ============================================================
// FUNGSI: kirimDataBatching
// Mengemas kumpulan data sensor yang terkumpul dalam memori dan mengirimkannya sekaligus via MQTT
// ============================================================
void kirimDataBatching() {
  // Kalau kardus memori (buffer) sudah terisi penuh (50 data), saatnya mengirimkan data secara batch!
  if (sampleCount >= MAX_SAMPLES) {
    static char finalPayload[BUFFER_SIZE + 64]; // Variabel statis untuk menampung format payload JSON akhir
    
    // Membungkus seluruh data array sampel sensor ke dalam format struktur JSON utama
    int len = snprintf(finalPayload, sizeof(finalPayload),
                         "{\"data\":[%s],\"count\":%d}", dataBuffer, sampleCount);

    // Jika panjang payload valid dan tidak melebihi kapasitas, kirim paket data ke topik MQTT HiveMQ
    if (len > 0 && (size_t)len < sizeof(finalPayload)) {
      client.publish(mqtt_topic, finalPayload);
    }
    
    // Mengosongkan kembali kardus memori (buffer) untuk menampung putaran data sensor selanjutnya
    bufferPos   = 0;
    sampleCount = 0;
  }
  
  // Wajib dipanggil secara rutin agar klien MQTT dapat memproses pesan masuk/keluar dan koneksi tidak terputus
  client.loop();
}