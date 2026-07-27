#include <cstdint>
#include <fstream>
#include <iostream>

#pragma pack(push, 1)
struct FileHeader {
  char magic[4];
  uint16_t version;
  uint16_t record_size;
  int64_t created_ns;
};
struct DiskRecord {
  uint32_t device_id, boot_id, packet_sequence, sample_sequence;
  uint64_t esp_time_us;
  int64_t rk_time_ns, receive_time_ns, sync_offset_ns;
  uint32_t sync_rtt_us;
  uint16_t raw_angle;
  uint8_t status, sync_quality, reserved[8];
};
#pragma pack(pop)

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: as5600_to_csv input.bin output.csv\n";
    return 2;
  }
  std::ifstream input(argv[1], std::ios::binary);
  std::ofstream output(argv[2]);
  FileHeader header{};
  input.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!input || std::string(header.magic, 4) != "ASB1" ||
      header.version != 1 || header.record_size != sizeof(DiskRecord)) {
    std::cerr << "invalid or unsupported file\n";
    return 1;
  }
  output << "device_id,boot_id,packet_sequence,sample_sequence,esp_time_us,"
            "rk_time_ns,receive_time_ns,raw_angle,angle_degrees,status,"
            "sync_quality,sync_offset_ns,sync_rtt_us\n";
  DiskRecord record{};
  uint64_t count = 0;
  while (input.read(reinterpret_cast<char*>(&record), sizeof(record))) {
    const double angle = record.raw_angle * 360.0 / 4096.0;
    output << record.device_id << ',' << record.boot_id << ','
           << record.packet_sequence << ',' << record.sample_sequence << ','
           << record.esp_time_us << ',' << record.rk_time_ns << ','
           << record.receive_time_ns << ',' << record.raw_angle << ',' << angle
           << ',' << static_cast<unsigned>(record.status) << ','
           << static_cast<unsigned>(record.sync_quality) << ','
           << record.sync_offset_ns << ',' << record.sync_rtt_us << '\n';
    ++count;
  }
  if (!input.eof()) {
    std::cerr << "truncated record\n";
    return 1;
  }
  std::cout << "converted " << count << " records\n";
}
