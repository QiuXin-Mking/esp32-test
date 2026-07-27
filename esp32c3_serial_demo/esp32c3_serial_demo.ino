#include <Arduino.h>

void setup() {
  Serial.begin(115200);

  const unsigned long waitStartedAt = millis();
  while (!Serial && millis() - waitStartedAt < 3000) {
    delay(10);
  }

  Serial.println();
  Serial.println("ESP32-C3 Super Mini serial test");
  Serial.printf("Chip: %s, revision %d\n", ESP.getChipModel(), ESP.getChipRevision());
  Serial.printf("CPU: %d MHz\n", ESP.getCpuFreqMHz());
  Serial.println("Boot successful.");
}

void loop() {
  static unsigned long heartbeat = 0;
  Serial.printf("Heartbeat %lu | uptime %lu ms\n", heartbeat++, millis());
  delay(1000);
}
