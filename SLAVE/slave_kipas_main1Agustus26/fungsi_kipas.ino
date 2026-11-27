// ============================================================
// FUNGSI TAMBAHAN SLAVE KIPAS
// Mengirim laporan status aktual balik ke Master via ESP-NOW.
// Dipanggil dari loop(), BUKAN dari dalam callback OnDataRecv().
// ============================================================

void kirimStatusKeMaster(uint8_t nilaiAktual) {
  statusKirim.nilai_aktual = nilaiAktual;
  statusKirim.modeManual   = modeManual;
  statusKirim.uptimeDetik  = millis() / 1000;
  statusKirim.resetReason  = alasanReset;
  esp_now_send(macMaster, (uint8_t *) &statusKirim, sizeof(statusKirim));
}