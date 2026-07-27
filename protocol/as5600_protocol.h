#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace as5600_protocol {

constexpr std::array<uint8_t, 4> kMagic{{'A', 'S', '5', '6'}};
constexpr uint8_t kVersion = 1;
constexpr uint8_t kTypeData = 1;
constexpr uint8_t kTypeSyncRequest = 2;
constexpr uint8_t kTypeSyncResponse = 3;
constexpr uint8_t kSamplesPerPacket = 6;
constexpr size_t kDataPacketSize = 180;
constexpr size_t kSyncRequestSize = 32;
constexpr size_t kSyncResponseSize = 48;

struct Sample {
  uint32_t sequence = 0;
  uint64_t esp_time_us = 0;
  int64_t rk_time_ns = 0;
  uint16_t raw_angle = 0;
  uint8_t status = 0;
  uint8_t sync_quality = 0;
};

struct DataPacket {
  uint32_t device_id = 0;
  uint32_t boot_id = 0;
  uint32_t packet_sequence = 0;
  int64_t sync_offset_ns = 0;
  uint32_t sync_rtt_us = 0;
  std::array<Sample, kSamplesPerPacket> samples{};
};

struct SyncRequest {
  uint32_t device_id = 0;
  uint32_t boot_id = 0;
  uint32_t request_sequence = 0;
  uint64_t t1_esp_us = 0;
};

struct SyncResponse {
  SyncRequest request{};
  int64_t t2_rk_ns = 0;
  int64_t t3_rk_ns = 0;
};

uint32_t crc32(const uint8_t* data, size_t size);
std::vector<uint8_t> encodeData(const DataPacket& packet);
bool decodeData(const uint8_t* data, size_t size, DataPacket& packet);
std::vector<uint8_t> encodeSyncRequest(const SyncRequest& request);
bool decodeSyncRequest(const uint8_t* data, size_t size, SyncRequest& request);
std::vector<uint8_t> encodeSyncResponse(const SyncResponse& response);
bool decodeSyncResponse(const uint8_t* data, size_t size, SyncResponse& response);

}  // namespace as5600_protocol
