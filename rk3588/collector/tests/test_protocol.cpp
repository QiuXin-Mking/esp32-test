#include "as5600_protocol.h"

#include <cassert>
#include <iostream>

using namespace as5600_protocol;

int main() {
  DataPacket source;
  source.device_id = 0x11223344;
  source.boot_id = 7;
  source.packet_sequence = 9;
  source.sync_offset_ns = -123456;
  source.sync_rtt_us = 800;
  for (size_t i = 0; i < source.samples.size(); ++i) {
    source.samples[i] = {static_cast<uint32_t>(100 + i),
                         1000000 + i * 3333,
                         2000000000 + static_cast<int64_t>(i) * 3333333,
                         static_cast<uint16_t>(2000 + i),
                         3,
                         2};
  }
  auto encoded = encodeData(source);
  assert(encoded.size() == kDataPacketSize);
  DataPacket decoded;
  assert(decodeData(encoded.data(), encoded.size(), decoded));
  assert(decoded.device_id == source.device_id);
  assert(decoded.sync_offset_ns == source.sync_offset_ns);
  assert(decoded.samples[5].sequence == 105);
  assert(decoded.samples[5].raw_angle == 2005);
  encoded[0] = 'X';
  assert(!decodeData(encoded.data(), encoded.size(), decoded));
  encoded = encodeData(source);
  encoded[20] ^= 1;
  assert(!decodeData(encoded.data(), encoded.size(), decoded));
  assert(!decodeData(encoded.data(), encoded.size() - 1, decoded));

  SyncRequest request{1, 2, 3, 4};
  auto requestBytes = encodeSyncRequest(request);
  SyncRequest requestDecoded;
  assert(requestBytes.size() == kSyncRequestSize);
  assert(decodeSyncRequest(requestBytes.data(), requestBytes.size(),
                           requestDecoded));
  assert(requestDecoded.t1_esp_us == 4);

  SyncResponse response{request, 500, 600};
  auto responseBytes = encodeSyncResponse(response);
  SyncResponse responseDecoded;
  assert(responseBytes.size() == kSyncResponseSize);
  assert(decodeSyncResponse(responseBytes.data(), responseBytes.size(),
                            responseDecoded));
  assert(responseDecoded.t2_rk_ns == 500);
  assert(responseDecoded.t3_rk_ns == 600);
  std::cout << "protocol tests passed\n";
}
