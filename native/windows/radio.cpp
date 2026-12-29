#include "hub.h"
#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt;
using namespace Windows::Foundation;
using namespace Windows::Devices::Bluetooth;
using namespace Windows::Devices::Bluetooth::GenericAttributeProfile;
using namespace Windows::Storage::Streams;
namespace {
GattServiceProvider provider{nullptr};
std::array<GattLocalCharacteristic, 3> reports{nullptr, nullptr, nullptr};
std::wstring status = L"蓝牙未开启";
std::set<std::string> clients;
int epoch = 0;
guid uuid(uint16_t id) { return BluetoothUuidHelper::FromShortId(id); }
IBuffer buffer(array_view<const uint8_t> bytes) {
  DataWriter writer;
  writer.WriteBytes(bytes);
  return writer.DetachBuffer();
}
void sendReport(const char *id, const uint8_t *bytes, int size) {
  if (size < 2 || bytes[0] < 1 || bytes[0] > 3)
    return;
  try {
    auto ch = reports[bytes[0] - 1];
    if (!ch)
      return;
    for (auto client : ch.SubscribedClients()) {
      if (to_string(client.Session().DeviceId().Id()) == std::string(id + 4)) {
        auto op =
            ch.NotifyValueAsync(buffer({bytes + 1, bytes + size}), client);
        op.Completed([](auto &&, AsyncStatus) {});
      }
    }
  } catch (hresult_error const &e) {
    status = e.message().c_str();
  }
}
fire_and_forget advertise(int generation) {
  try {
    auto result = co_await GattServiceProvider::CreateAsync(uuid(0x1812));
    if (generation != epoch)
      co_return;
    if (result.Error() != BluetoothError::Success) {
      status = L"系统不允许 HID 广播";
      co_return;
    }
    auto service = result.ServiceProvider();
    int n = 0;
    auto data = hub_descriptor(&n);
    const uint8_t info[] = {17, 1, 0, 3};
    for (int i = 0; i < 6; i++) {
      GattLocalCharacteristicParameters p;
      p.ReadProtectionLevel(GattProtectionLevel::EncryptionRequired);
      p.WriteProtectionLevel(GattProtectionLevel::EncryptionRequired);
      auto flags = GattCharacteristicProperties::Read;
      if (i == 0)
        p.StaticValue(buffer({info, info + 4}));
      if (i == 1)
        p.StaticValue(buffer({data, data + n}));
      if (i == 2)
        flags = GattCharacteristicProperties::WriteWithoutResponse;
      if (i >= 3)
        flags = GattCharacteristicProperties::Notify;
      p.CharacteristicProperties(flags);
      auto created = co_await service.Service().CreateCharacteristicAsync(
          uuid(0x2a4a + (std::min)(i, 3)), p);
      if (generation != epoch)
        co_return;
      auto ch = created.Characteristic();
      if (!ch) {
        status = L"蓝牙特征不可用";
        co_return;
      }
      if (i < 3)
        continue;
      GattLocalDescriptorParameters desc;
      const uint8_t ref[] = {uint8_t(i - 2), 1};
      desc.StaticValue(buffer({ref, ref + 2}));
      auto descriptor = co_await ch.CreateDescriptorAsync(uuid(0x2908), desc);
      if (generation != epoch)
        co_return;
      if (!descriptor.Descriptor()) {
        status = L"报告描述符不可用";
        co_return;
      }
      reports[i - 3] = ch;
    }
    provider = service;
    GattServiceProviderAdvertisingParameters adv;
    adv.IsConnectable(true);
    adv.IsDiscoverable(true);
    provider.StartAdvertising(adv);
    status = L"蓝牙广播已请求";
  } catch (hresult_error const &e) {
    if (generation == epoch)
      status = e.message().c_str();
  }
}
} // namespace
void radio_init() { init_apartment(apartment_type::single_threaded); }
void radio_start(bool on) {
  ++epoch;
  if (provider) {
    try {
      provider.StopAdvertising();
    } catch (hresult_error const &) {
    }
    provider = nullptr;
  }
  for (auto &id : clients)
    hub_ble(id.c_str(), 0, nullptr);
  clients.clear();
  for (auto &c : reports)
    c = nullptr;
  status = on ? L"正在启动蓝牙" : L"蓝牙未开启";
  if (on)
    advertise(epoch);
}
std::wstring radio_state() {
  if (provider)
    try {
      std::set<std::string> next;
      for (auto &ch : reports)
        for (auto client : ch.SubscribedClients())
          next.insert(to_string(client.Session().DeviceId().Id()));
      for (auto &id : clients)
        if (!next.count(id))
          hub_ble(id.c_str(), 0, nullptr);
      for (auto &id : next)
        if (!clients.count(id))
          hub_ble(id.c_str(), 1, sendReport);
      clients = next;
      if (provider.AdvertisementStatus() ==
          GattServiceProviderAdvertisementStatus::Started)
        status = L"正在广播";
    } catch (hresult_error const &e) {
      status = e.message().c_str();
    }
  return status;
}
