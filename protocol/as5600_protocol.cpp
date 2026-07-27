#include "as5600_protocol.h"

#include <cstring>

namespace as5600_protocol {
namespace {

class Writer {
 public:
  void u8(uint8_t value) { out.push_back(value); }
  void u16(uint16_t value) {
    u8(static_cast<uint8_t>(value >> 8));
    u8(static_cast<uint8_t>(value));
  }
  void u32(uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) u8(value >> shift);
  }
  void u64(uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) u8(value >> shift);
  }
  void i64(int64_t value) { u64(static_cast<uint64_t>(value)); }
  std::vector<uint8_t> out;
};

class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data(data), size(size) {}
  bool u8(uint8_t& value) {
    if (position + 1 > size) return false;
    value = data[position++];
    return true;
  }
  bool u16(uint16_t& value) {
    uint8_t a, b;
    if (!u8(a) || !u8(b)) return false;
    value = (static_cast<uint16_t>(a) << 8) | b;
    return true;
  }
  bool u32(uint32_t& value) {
    value = 0;
    for (int i = 0; i < 4; ++i) {
      uint8_t byte;
      if (!u8(byte)) return false;
      value = (value << 8) | byte;
    }
    return true;
  }
  bool u64(uint64_t& value) {
    value = 0;
    for (int i = 0; i < 8; ++i) {
      uint8_t byte;
      if (!u8(byte)) return false;
      value = (value << 8) | byte;
    }
    return true;
  }
  bool i64(int64_t& value) {
    uint64_t raw;
    if (!u64(raw)) return false;
    value = static_cast<int64_t>(raw);
    return true;
  }
  const uint8_t* data;
  size_t size;
  size_t position = 0;
};

void header(Writer& writer, uint8_t type, uint8_t count) {
  for (uint8_t byte : kMagic) writer.u8(byte);
  writer.u8(kVersion);
  writer.u8(type);
  writer.u8(count);
  writer.u8(0);
}

bool readHeader(Reader& reader, uint8_t expectedType, uint8_t expectedCount) {
  for (uint8_t expected : kMagic) {
    uint8_t actual;
    if (!reader.u8(actual) || actual != expected) return false;
  }
  uint8_t version, type, count, flags;
  return reader.u8(version) && reader.u8(type) && reader.u8(count) &&
         reader.u8(flags) && version == kVersion && type == expectedType &&
         count == expectedCount;
}

void appendCrc(Writer& writer) {
  writer.u32(crc32(writer.out.data(), writer.out.size()));
}

bool validCrc(const uint8_t* data, size_t size) {
  if (size < 4) return false;
  Reader reader(data + size - 4, 4);
  uint32_t expected;
  return reader.u32(expected) && crc32(data, size - 4) == expected;
}

}  // namespace

uint32_t crc32(const uint8_t* data, size_t size) {
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

std::vector<uint8_t> encodeData(const DataPacket& packet) {
  Writer writer;
  header(writer, kTypeData, kSamplesPerPacket);
  writer.u32(packet.device_id);
  writer.u32(packet.boot_id);
  writer.u32(packet.packet_sequence);
  writer.i64(packet.sync_offset_ns);
  writer.u32(packet.sync_rtt_us);
  for (const auto& sample : packet.samples) {
    writer.u32(sample.sequence);
    writer.u64(sample.esp_time_us);
    writer.i64(sample.rk_time_ns);
    writer.u16(sample.raw_angle);
    writer.u8(sample.status);
    writer.u8(sample.sync_quality);
  }
  appendCrc(writer);
  return writer.out;
}

bool decodeData(const uint8_t* data, size_t size, DataPacket& packet) {
  if (size != kDataPacketSize || !validCrc(data, size)) return false;
  Reader reader(data, size - 4);
  if (!readHeader(reader, kTypeData, kSamplesPerPacket) ||
      !reader.u32(packet.device_id) || !reader.u32(packet.boot_id) ||
      !reader.u32(packet.packet_sequence) ||
      !reader.i64(packet.sync_offset_ns) || !reader.u32(packet.sync_rtt_us))
    return false;
  for (auto& sample : packet.samples) {
    if (!reader.u32(sample.sequence) || !reader.u64(sample.esp_time_us) ||
        !reader.i64(sample.rk_time_ns) || !reader.u16(sample.raw_angle) ||
        !reader.u8(sample.status) || !reader.u8(sample.sync_quality))
      return false;
  }
  return reader.position == size - 4;
}

std::vector<uint8_t> encodeSyncRequest(const SyncRequest& request) {
  Writer writer;
  header(writer, kTypeSyncRequest, 0);
  writer.u32(request.device_id);
  writer.u32(request.boot_id);
  writer.u32(request.request_sequence);
  writer.u64(request.t1_esp_us);
  appendCrc(writer);
  return writer.out;
}

bool decodeSyncRequest(const uint8_t* data, size_t size, SyncRequest& request) {
  if (size != kSyncRequestSize || !validCrc(data, size)) return false;
  Reader reader(data, size - 4);
  return readHeader(reader, kTypeSyncRequest, 0) &&
         reader.u32(request.device_id) && reader.u32(request.boot_id) &&
         reader.u32(request.request_sequence) &&
         reader.u64(request.t1_esp_us) && reader.position == size - 4;
}

std::vector<uint8_t> encodeSyncResponse(const SyncResponse& response) {
  Writer writer;
  header(writer, kTypeSyncResponse, 0);
  writer.u32(response.request.device_id);
  writer.u32(response.request.boot_id);
  writer.u32(response.request.request_sequence);
  writer.u64(response.request.t1_esp_us);
  writer.i64(response.t2_rk_ns);
  writer.i64(response.t3_rk_ns);
  appendCrc(writer);
  return writer.out;
}

bool decodeSyncResponse(const uint8_t* data, size_t size,
                        SyncResponse& response) {
  if (size != kSyncResponseSize || !validCrc(data, size)) return false;
  Reader reader(data, size - 4);
  return readHeader(reader, kTypeSyncResponse, 0) &&
         reader.u32(response.request.device_id) &&
         reader.u32(response.request.boot_id) &&
         reader.u32(response.request.request_sequence) &&
         reader.u64(response.request.t1_esp_us) &&
         reader.i64(response.t2_rk_ns) && reader.i64(response.t3_rk_ns) &&
         reader.position == size - 4;
}

}  // namespace as5600_protocol
