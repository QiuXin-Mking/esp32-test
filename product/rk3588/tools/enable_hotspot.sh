#!/usr/bin/env bash
# Configure and activate the RK3588's dedicated ESP32-C3 Wi-Fi AP.
#
# The existing NetworkManager profile retains its WPA password, so normal
# activation does not require a password argument or expose a secret in this
# repository. If the profile is missing, the script asks for the password once
# and creates it.

set -Eeuo pipefail

PROFILE_NAME="${AP_PROFILE_NAME:-Hotspot}"
INTERFACE_NAME="${AP_INTERFACE_NAME:-wlan0}"
SSID="${AP_SSID:-Hotspot-lubancat}"
ADDRESS_CIDR="${AP_ADDRESS_CIDR:-10.42.0.1/24}"

if [[ ${EUID} -ne 0 ]]; then
  echo "Run as root, for example: sudo $0" >&2
  exit 1
fi

if ! command -v nmcli >/dev/null 2>&1; then
  echo "NetworkManager (nmcli) is required." >&2
  exit 1
fi

profile_type="$(nmcli -g connection.type connection show "$PROFILE_NAME" 2>/dev/null || true)"
if [[ -z "$profile_type" ]]; then
  read -r -s -p "Password for AP ${SSID}: " ap_password
  echo
  if [[ ${#ap_password} -lt 8 ]]; then
    echo "WPA2 password must contain at least 8 characters." >&2
    exit 1
  fi

  nmcli connection add type wifi ifname "$INTERFACE_NAME" \
    con-name "$PROFILE_NAME" autoconnect no ssid "$SSID"
  nmcli connection modify "$PROFILE_NAME" \
    802-11-wireless-security.key-mgmt wpa-psk \
    802-11-wireless-security.psk "$ap_password"
elif [[ "$profile_type" != "802-11-wireless" && "$profile_type" != "wifi" ]]; then
  echo "Connection profile ${PROFILE_NAME} is not a Wi-Fi profile." >&2
  exit 1
fi

nmcli connection modify "$PROFILE_NAME" \
  connection.interface-name "$INTERFACE_NAME" \
  connection.autoconnect no \
  802-11-wireless.mode ap \
  802-11-wireless.ssid "$SSID" \
  ipv4.method shared \
  ipv4.addresses "$ADDRESS_CIDR" \
  ipv6.method ignore

nmcli connection up "$PROFILE_NAME" ifname "$INTERFACE_NAME"

echo "AP activated."
nmcli -f GENERAL.STATE,GENERAL.CONNECTION,IP4.ADDRESS device show "$INTERFACE_NAME"
iw dev "$INTERFACE_NAME" info
