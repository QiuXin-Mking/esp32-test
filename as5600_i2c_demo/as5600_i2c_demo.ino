#include <Arduino.h>
#include <Wire.h>
#include <esp_timer.h>

namespace {

constexpr int kSdaPin = 4;
constexpr int kSclPin = 5;
constexpr uint32_t kI2cFrequencyHz = 400000;
constexpr uint32_t kSerialBaudRate = 115200;
constexpr uint32_t kSampleRateHz = 300;
constexpr uint32_t kReportEverySamples = 30;
constexpr uint32_t kBasePeriodUs = 1000000U / kSampleRateHz;
constexpr uint32_t kPeriodRemainder = 1000000U % kSampleRateHz;

constexpr uint8_t kAs5600Address = 0x36;
constexpr uint8_t kStatusRegister = 0x0B;
constexpr uint8_t kAngleHighRegister = 0x0E;

constexpr uint8_t kStatusMagnetDetected = 1U << 5;
constexpr uint8_t kStatusMagnetTooWeak = 1U << 4;
constexpr uint8_t kStatusMagnetTooStrong = 1U << 3;

bool readRegisters(uint8_t firstRegister, uint8_t *data, size_t length) {
  Wire.beginTransmission(kAs5600Address);
  Wire.write(firstRegister);

  if (Wire.endTransmission(false) != 0) {
    return false;
  }

  const size_t received = Wire.requestFrom(
      static_cast<uint16_t>(kAs5600Address),
      length,
      true);

  if (received != length) {
    return false;
  }

  for (size_t index = 0; index < length; ++index) {
    data[index] = Wire.read();
  }

  return true;
}

bool readAngle(uint16_t &rawAngle) {
  uint8_t data[2] = {};

  if (!readRegisters(kAngleHighRegister, data, sizeof(data))) {
    return false;
  }

  rawAngle =
      ((static_cast<uint16_t>(data[0]) & 0x0F) << 8) |
      static_cast<uint16_t>(data[1]);
  return true;
}

bool readStatus(uint8_t &status) {
  return readRegisters(kStatusRegister, &status, 1);
}

const char *describeMagnet(uint8_t status) {
  if (status & kStatusMagnetTooStrong) {
    return "too strong";
  }

  if (status & kStatusMagnetTooWeak) {
    return "too weak";
  }

  if (status & kStatusMagnetDetected) {
    return "detected";
  }

  return "not detected";
}

bool detectAS5600() {
  Wire.beginTransmission(kAs5600Address);
  return Wire.endTransmission() == 0;
}

uint32_t nextPeriodUs() {
  static uint32_t remainderAccumulator = 0;
  uint32_t periodUs = kBasePeriodUs;

  remainderAccumulator += kPeriodRemainder;
  if (remainderAccumulator >= kSampleRateHz) {
    remainderAccumulator -= kSampleRateHz;
    ++periodUs;
  }

  return periodUs;
}

}  // namespace

void setup() {
  Serial.begin(kSerialBaudRate);

  const uint32_t serialWaitStartedAt = millis();
  while (!Serial && millis() - serialWaitStartedAt < 3000) {
    delay(10);
  }

  Serial.println();
  Serial.println("ESP32-C3 + AS5600 I2C demo");
  Serial.printf(
      "SDA=GPIO%d, SCL=GPIO%d, address=0x%02X, sample=%u Hz\n",
      kSdaPin,
      kSclPin,
      kAs5600Address,
      kSampleRateHz);

  if (!Wire.begin(kSdaPin, kSclPin, kI2cFrequencyHz)) {
    Serial.println("ERROR: I2C initialization failed.");
    return;
  }

  if (detectAS5600()) {
    Serial.println("AS5600 detected.");
  } else {
    Serial.println("ERROR: AS5600 not found. Check power, GND, SDA and SCL.");
  }
}

void loop() {
  static int64_t nextSampleAtUs = esp_timer_get_time();
  static int64_t statisticsStartedAtUs = nextSampleAtUs;
  static uint32_t samplesSinceReport = 0;
  static uint32_t attemptedSamples = 0;
  static uint32_t totalSamples = 0;
  static uint32_t readErrors = 0;
  static uint32_t missedSamples = 0;
  static uint32_t maxLatenessUs = 0;
  static uint16_t latestRawAngle = 0;
  static uint8_t latestStatus = 0;

  const int64_t nowUs = esp_timer_get_time();
  if (nowUs < nextSampleAtUs) {
    return;
  }

  const uint32_t latenessUs = static_cast<uint32_t>(nowUs - nextSampleAtUs);
  maxLatenessUs = max(maxLatenessUs, latenessUs);

  ++attemptedSamples;
  ++samplesSinceReport;

  if (readAngle(latestRawAngle)) {
    ++totalSamples;
  } else {
    ++readErrors;
  }

  nextSampleAtUs += nextPeriodUs();

  const int64_t afterReadUs = esp_timer_get_time();
  while (afterReadUs >= nextSampleAtUs) {
    nextSampleAtUs += nextPeriodUs();
    ++missedSamples;
  }

  if (samplesSinceReport < kReportEverySamples) {
    return;
  }

  readStatus(latestStatus);

  const int64_t reportAtUs = esp_timer_get_time();
  const uint64_t elapsedUs =
      static_cast<uint64_t>(reportAtUs - statisticsStartedAtUs);
  const float measuredRateHz =
      elapsedUs > 0
          ? static_cast<float>(attemptedSamples) * 1000000.0f /
                static_cast<float>(elapsedUs)
          : 0.0f;
  const float angleDegrees =
      static_cast<float>(latestRawAngle) * 360.0f / 4096.0f;

  Serial.printf(
      "raw=%4u | angle=%7.2f deg | magnet=%s | rate=%.2f Hz | "
      "max_late=%u us | missed=%u | errors=%u\n",
      latestRawAngle,
      angleDegrees,
      describeMagnet(latestStatus),
      measuredRateHz,
      maxLatenessUs,
      missedSamples,
      readErrors);

  samplesSinceReport = 0;
}
