#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_timer.h>
#include "credentials.private.h"

namespace {
constexpr int kSda = 4, kScl = 5;
constexpr uint8_t kAs5600 = 0x36, kAngleReg = 0x0E, kStatusReg = 0x0B;
const IPAddress kServer(10, 42, 0, 1);
constexpr uint16_t kDataPort = 46000, kSyncPort = 46001;
constexpr uint32_t kDeviceId = 0xC3005600;
constexpr size_t kRingSize = 192, kBatch = 6;
constexpr uint8_t kUnsynced = 0, kAcquiring = 1, kLocked = 2;

struct Sample {
  uint32_t sequence;
  uint64_t esp_us;
  int64_t rk_ns;
  uint16_t angle;
  uint8_t status;
  uint8_t quality;
};

Sample ring[kRingSize]{};
volatile size_t ringHead = 0, ringTail = 0;
portMUX_TYPE ringMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t overruns = 0, sampleMissed = 0, maxLateUs = 0;
volatile int64_t clockOffsetNs = 0;
volatile uint32_t syncRttUs = UINT32_MAX;
volatile uint8_t syncQuality = kUnsynced;
uint32_t bootId = 0, packetSequence = 0, syncSequence = 0;
WiFiUDP dataUdp, syncUdp;

uint32_t crc32(const uint8_t* data, size_t size) {
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

struct Writer {
  uint8_t* p;
  void u8(uint8_t v) { *p++ = v; }
  void u16(uint16_t v) { u8(v >> 8); u8(v); }
  void u32(uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) u8(v >> s);
  }
  void u64(uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) u8(v >> s);
  }
  void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
};

uint32_t readU32(const uint8_t*& p) {
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v = (v << 8) | *p++;
  return v;
}
uint64_t readU64(const uint8_t*& p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v = (v << 8) | *p++;
  return v;
}

bool readAs5600(uint16_t& angle, uint8_t& status) {
  Wire.beginTransmission(kAs5600);
  Wire.write(kAngleReg);
  if (Wire.endTransmission(false) != 0 ||
      Wire.requestFrom(kAs5600, static_cast<uint8_t>(2)) != 2)
    return false;
  angle = ((Wire.read() & 0x0F) << 8) | Wire.read();
  Wire.beginTransmission(kAs5600);
  Wire.write(kStatusReg);
  if (Wire.endTransmission(false) != 0 ||
      Wire.requestFrom(kAs5600, static_cast<uint8_t>(1)) != 1)
    return false;
  status = 1;
  const uint8_t magnetic = Wire.read();
  if (magnetic & (1 << 5)) status |= 1 << 1;
  if (magnetic & (1 << 4)) status |= 1 << 2;
  if (magnetic & (1 << 3)) status |= 1 << 3;
  return true;
}

uint32_t nextPeriodUs() {
  static uint16_t remainder = 0;
  uint32_t period = 3333;
  remainder += 100;
  if (remainder >= 300) {
    remainder -= 300;
    ++period;
  }
  return period;
}

void pushSample(const Sample& sample) {
  portENTER_CRITICAL(&ringMux);
  const size_t next = (ringHead + 1) % kRingSize;
  if (next == ringTail) {
    ringTail = (ringTail + 1) % kRingSize;
    ++overruns;
  }
  ring[ringHead] = sample;
  ringHead = next;
  portEXIT_CRITICAL(&ringMux);
}

bool popBatch(Sample* samples) {
  portENTER_CRITICAL(&ringMux);
  size_t available =
      ringHead >= ringTail ? ringHead - ringTail : kRingSize - ringTail + ringHead;
  if (available < kBatch) {
    portEXIT_CRITICAL(&ringMux);
    return false;
  }
  for (size_t i = 0; i < kBatch; ++i) {
    samples[i] = ring[ringTail];
    ringTail = (ringTail + 1) % kRingSize;
  }
  portEXIT_CRITICAL(&ringMux);
  return true;
}

void sampleTask(void*) {
  // Do not create samples that cannot be delivered. Sampling begins only after
  // Wi-Fi is connected and the RK3588 clock relationship has been acquired.
  while (syncQuality != kLocked) vTaskDelay(pdMS_TO_TICKS(10));
  uint32_t sequence = 0;
  int64_t deadline = esp_timer_get_time() + nextPeriodUs();
  for (;;) {
    int64_t now = esp_timer_get_time();
    int64_t remaining = deadline - now;
    if (remaining > 1500) {
      vTaskDelay(pdMS_TO_TICKS(1));
      continue;
    }
    if (remaining > 0) {
      delayMicroseconds(static_cast<uint32_t>(remaining));
      now = esp_timer_get_time();
    }
    uint32_t late = now > deadline ? static_cast<uint32_t>(now - deadline) : 0;
    if (late > maxLateUs) maxLateUs = late;
    Sample sample{};
    sample.sequence = sequence++;
    sample.esp_us = static_cast<uint64_t>(now);
    sample.rk_ns = static_cast<int64_t>(sample.esp_us * 1000ULL) + clockOffsetNs;
    sample.quality = syncQuality;
    if (!readAs5600(sample.angle, sample.status)) sample.status = 0;
    pushSample(sample);
    deadline += nextPeriodUs();
    now = esp_timer_get_time();
    while (now >= deadline) {
      deadline += nextPeriodUs();
      ++sampleMissed;
    }
  }
}

void packetHeader(Writer& w, uint8_t type, uint8_t count) {
  w.u8('A'); w.u8('S'); w.u8('5'); w.u8('6');
  w.u8(1); w.u8(type); w.u8(count); w.u8(0);
}

void sendDataBatch(const Sample* samples) {
  uint8_t bytes[180]{};
  Writer w{bytes};
  packetHeader(w, 1, 6);
  w.u32(kDeviceId); w.u32(bootId); w.u32(packetSequence++);
  w.i64(clockOffsetNs); w.u32(syncRttUs);
  for (size_t i = 0; i < kBatch; ++i) {
    w.u32(samples[i].sequence); w.u64(samples[i].esp_us);
    w.i64(samples[i].rk_ns); w.u16(samples[i].angle);
    w.u8(samples[i].status); w.u8(samples[i].quality);
  }
  w.u32(crc32(bytes, 176));
  dataUdp.beginPacket(kServer, kDataPort);
  dataUdp.write(bytes, sizeof(bytes));
  dataUdp.endPacket();
}

void sendSyncRequest(uint64_t t1) {
  uint8_t bytes[32]{};
  Writer w{bytes};
  packetHeader(w, 2, 0);
  w.u32(kDeviceId); w.u32(bootId); w.u32(syncSequence++);
  w.u64(t1); w.u32(crc32(bytes, 28));
  syncUdp.beginPacket(kServer, kSyncPort);
  syncUdp.write(bytes, sizeof(bytes));
  syncUdp.endPacket();
}

void receiveSyncResponse() {
  int size = syncUdp.parsePacket();
  if (size != 48) return;
  uint8_t bytes[48]{};
  if (syncUdp.read(bytes, sizeof(bytes)) != sizeof(bytes) ||
      crc32(bytes, 44) !=
          (static_cast<uint32_t>(bytes[44]) << 24 |
           static_cast<uint32_t>(bytes[45]) << 16 |
           static_cast<uint32_t>(bytes[46]) << 8 | bytes[47]))
    return;
  const uint64_t t4 = esp_timer_get_time();
  const uint8_t* p = bytes + 8;
  if (readU32(p) != kDeviceId || readU32(p) != bootId) return;
  readU32(p);
  const uint64_t t1 = readU64(p);
  const int64_t t2 = static_cast<int64_t>(readU64(p));
  const int64_t t3 = static_cast<int64_t>(readU64(p));
  const int64_t serverUs = (t3 - t2) / 1000;
  const int64_t rtt = static_cast<int64_t>(t4 - t1) - serverUs;
  if (rtt < 0 || rtt > 20000) return;
  const int64_t candidate =
      ((t2 + t3) / 2) - static_cast<int64_t>((t1 + t4) * 500ULL);
  static uint8_t accepted = 0;
  if (syncQuality != kLocked || static_cast<uint32_t>(rtt) <= syncRttUs + 500) {
    clockOffsetNs = candidate;
    syncRttUs = static_cast<uint32_t>(rtt);
    if (++accepted >= 5) syncQuality = kLocked;
    else syncQuality = kAcquiring;
  }
}

void networkTask(void*) {
  dataUdp.begin(46002);
  syncUdp.begin(46003);
  int64_t lastSync = 0;
  Sample batch[kBatch]{};
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      syncQuality = kUnsynced;
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      for (int i = 0; i < 50 && WiFi.status() != WL_CONNECTED; ++i)
        vTaskDelay(pdMS_TO_TICKS(100));
      lastSync = 0;
    }
    receiveSyncResponse();
    const int64_t now = esp_timer_get_time();
    const int64_t interval = syncQuality == kLocked ? 1000000 : 100000;
    if (WiFi.status() == WL_CONNECTED && now - lastSync >= interval) {
      sendSyncRequest(static_cast<uint64_t>(now));
      lastSync = now;
    }
    if (WiFi.status() == WL_CONNECTED && popBatch(batch)) sendDataBatch(batch);
    // ESP32-C3 is single-core. Yield one RTOS tick so the Wi-Fi/LwIP tasks can
    // run reliably; a busy polling loop can prevent association entirely.
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  Wire.begin(kSda, kScl, 400000);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  bootId = esp_random();
  xTaskCreate(sampleTask, "sample", 4096, nullptr, 4, nullptr);
  xTaskCreate(networkTask, "network", 6144, nullptr, 2, nullptr);
}

void loop() {
  static int64_t last = 0;
  const int64_t now = esp_timer_get_time();
  if (now - last >= 1000000 && Serial.availableForWrite() > 96) {
    Serial.printf("wifi=%d sync=%u rtt=%u late=%u missed=%u overrun=%u\n",
                  WiFi.status() == WL_CONNECTED, syncQuality, syncRttUs,
                  maxLateUs, sampleMissed, overruns);
    maxLateUs = 0;
    last = now;
  }
  delay(10);
}
