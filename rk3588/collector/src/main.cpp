#include "as5600_protocol.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>

using namespace as5600_protocol;

namespace {
volatile sig_atomic_t running = 1;
void stop(int) { running = 0; }

#pragma pack(push, 1)
struct FileHeader {
  char magic[4] = {'A', 'S', 'B', '1'};
  uint16_t version = 1;
  uint16_t record_size = 64;
  int64_t created_ns = 0;
};

struct DiskRecord {
  uint32_t device_id;
  uint32_t boot_id;
  uint32_t packet_sequence;
  uint32_t sample_sequence;
  uint64_t esp_time_us;
  int64_t rk_time_ns;
  int64_t receive_time_ns;
  int64_t sync_offset_ns;
  uint32_t sync_rtt_us;
  uint16_t raw_angle;
  uint8_t status;
  uint8_t sync_quality;
  uint8_t reserved[8]{};
};
#pragma pack(pop)
static_assert(sizeof(DiskRecord) == 64);

int64_t realtimeNs() {
  timespec ts{};
  clock_gettime(CLOCK_REALTIME, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

int makeSocket(uint16_t port) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

std::string outputName(const std::string& directory) {
  char stamp[32]{};
  time_t now = time(nullptr);
  tm utc{};
  gmtime_r(&now, &utc);
  strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &utc);
  return directory + "/as5600_" + stamp + ".bin";
}
}  // namespace

int main(int argc, char** argv) {
  const std::string dataDirectory = argc > 1 ? argv[1] : "./data";
  std::filesystem::create_directories(dataDirectory);
  const std::string fileName = outputName(dataDirectory);
  std::ofstream output(fileName, std::ios::binary | std::ios::out);
  if (!output) {
    std::cerr << "cannot open " << fileName << "\n";
    return 1;
  }
  FileHeader fileHeader;
  fileHeader.created_ns = realtimeNs();
  output.write(reinterpret_cast<const char*>(&fileHeader), sizeof(fileHeader));

  int dataSocket = makeSocket(46000);
  int syncSocket = makeSocket(46001);
  if (dataSocket < 0 || syncSocket < 0) {
    std::cerr << "cannot bind UDP ports 46000/46001\n";
    return 1;
  }
  signal(SIGINT, stop);
  signal(SIGTERM, stop);
  std::cout << "collector listening data=:46000 sync=:46001 file=" << fileName
            << "\n";

  std::unordered_map<uint64_t, uint32_t> expectedSequence;
  uint64_t totalSamples = 0, lostSamples = 0, badPackets = 0;
  uint64_t duplicatePackets = 0, outOfOrderPackets = 0;
  auto lastReport = std::chrono::steady_clock::now();
  uint64_t reportStartSamples = 0;
  uint16_t latestAngle = 0;
  uint8_t latestQuality = 0;
  uint32_t latestRtt = 0;

  std::array<uint8_t, 2048> buffer{};
  while (running) {
    pollfd descriptors[2]{{dataSocket, POLLIN, 0}, {syncSocket, POLLIN, 0}};
    int ready = poll(descriptors, 2, 200);
    if (ready < 0 && errno != EINTR) break;

    if (descriptors[1].revents & POLLIN) {
      sockaddr_in peer{};
      socklen_t peerSize = sizeof(peer);
      ssize_t count = recvfrom(syncSocket, buffer.data(), buffer.size(), 0,
                               reinterpret_cast<sockaddr*>(&peer), &peerSize);
      const int64_t t2 = realtimeNs();
      SyncRequest request;
      if (count > 0 &&
          decodeSyncRequest(buffer.data(), static_cast<size_t>(count), request)) {
        SyncResponse response;
        response.request = request;
        response.t2_rk_ns = t2;
        response.t3_rk_ns = realtimeNs();
        auto bytes = encodeSyncResponse(response);
        sendto(syncSocket, bytes.data(), bytes.size(), 0,
               reinterpret_cast<sockaddr*>(&peer), peerSize);
      }
    }

    if (descriptors[0].revents & POLLIN) {
      sockaddr_in peer{};
      socklen_t peerSize = sizeof(peer);
      ssize_t count = recvfrom(dataSocket, buffer.data(), buffer.size(), 0,
                               reinterpret_cast<sockaddr*>(&peer), &peerSize);
      const int64_t receiveNs = realtimeNs();
      DataPacket packet;
      if (count <= 0 ||
          !decodeData(buffer.data(), static_cast<size_t>(count), packet)) {
        ++badPackets;
      } else {
        uint64_t key = (static_cast<uint64_t>(packet.device_id) << 32) |
                       packet.boot_id;
        auto found = expectedSequence.find(key);
        if (found != expectedSequence.end()) {
          const uint32_t first = packet.samples.front().sequence;
          if (first > found->second)
            lostSamples += static_cast<uint32_t>(first - found->second);
          else if (first == found->second - kSamplesPerPacket)
            ++duplicatePackets;
          else if (first < found->second)
            ++outOfOrderPackets;
        }
        expectedSequence[key] =
            packet.samples.back().sequence + static_cast<uint32_t>(1);

        for (const auto& sample : packet.samples) {
          DiskRecord record{};
          record.device_id = packet.device_id;
          record.boot_id = packet.boot_id;
          record.packet_sequence = packet.packet_sequence;
          record.sample_sequence = sample.sequence;
          record.esp_time_us = sample.esp_time_us;
          record.rk_time_ns = sample.rk_time_ns;
          record.receive_time_ns = receiveNs;
          record.sync_offset_ns = packet.sync_offset_ns;
          record.sync_rtt_us = packet.sync_rtt_us;
          record.raw_angle = sample.raw_angle;
          record.status = sample.status;
          record.sync_quality = sample.sync_quality;
          output.write(reinterpret_cast<const char*>(&record), sizeof(record));
          ++totalSamples;
          latestAngle = sample.raw_angle;
          latestQuality = sample.sync_quality;
          latestRtt = packet.sync_rtt_us;
        }
      }
    }

    auto now = std::chrono::steady_clock::now();
    if (now - lastReport >= std::chrono::seconds(1)) {
      const double seconds =
          std::chrono::duration<double>(now - lastReport).count();
      const double rate = (totalSamples - reportStartSamples) / seconds;
      std::cout << "rate=" << rate << "Hz total=" << totalSamples
                << " lost=" << lostSamples << " bad=" << badPackets
                << " duplicate=" << duplicatePackets
                << " out_of_order=" << outOfOrderPackets
                << " angle=" << latestAngle << " sync="
                << static_cast<int>(latestQuality) << " rtt_us=" << latestRtt
                << "\n";
      output.flush();
      reportStartSamples = totalSamples;
      lastReport = now;
    }
  }
  output.flush();
  close(dataSocket);
  close(syncSocket);
  std::cout << "collector stopped total=" << totalSamples
            << " file=" << fileName << "\n";
}
