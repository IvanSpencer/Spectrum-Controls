#pragma once
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>

constexpr const char* COLOR_SERVICE_UUID = "793b1000-80e2-4c0f-8c2e-3cb44b1a9281";
constexpr const char* COLOR_COMMAND_UUID = "793b1001-80e2-4c0f-8c2e-3cb44b1a9281";
constexpr const char* COLOR_READ_UUID = "793b1002-80e2-4c0f-8c2e-3cb44b1a9281";
constexpr const char* RESPONSE_READ_UUID = "793b1003-80e2-4c0f-8c2e-3cb44b1a9281";

// Commands are [band, red, green, blue], [254] save, [255] defaults.
class ColorCommandCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* characteristic) override {
    auto value = characteristic->getValue();
    const uint8_t* data = (const uint8_t*)value.c_str();
    size_t size = value.length();
    if (size == 4 && data[0] < NUM_BANDS) {
      bandColors[data[0]] = ((uint32_t)data[1] << 16) |
                            ((uint32_t)data[2] << 8) | data[3];
    } else if (size == 2 && data[0] == 252) {
      outputMask = data[1] & 3;
    } else if (size == 3 && data[0] == 253) {
      attack = data[1] / 255.0f;
      release = data[2] / 255.0f;
    } else if (size == 1 && data[0] == 254) {
      colorPrefs.putFloat("attack", attack);
      colorPrefs.putFloat("release", release);
      colorPrefs.putUChar("outputs", outputMask);
      for (int i = 0; i < NUM_BANDS; ++i) {
        char key[8]; snprintf(key, sizeof(key), "c%d", i);
        colorPrefs.putUInt(key, bandColors[i]);
      }
    } else if (size == 1 && data[0] == 255) {
      for (int i = 0; i < NUM_BANDS; ++i) bandColors[i] = DEFAULT_BAND_COLORS[i];
      attack = DEFAULT_ATTACK;
      release = DEFAULT_RELEASE;
      outputMask = 3;
    }
  }
};

class ColorReadCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic* characteristic) override {
    uint8_t data[NUM_BANDS * 3];
    for (int i = 0; i < NUM_BANDS; ++i) {
      data[3*i] = bandColors[i] >> 16;
      data[3*i+1] = bandColors[i] >> 8;
      data[3*i+2] = bandColors[i];
    }
    characteristic->setValue(data, sizeof(data));
  }
};

class ResponseReadCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic* characteristic) override {
    uint8_t data[] = {(uint8_t)roundf(attack * 255), (uint8_t)roundf(release * 255), outputMask};
    characteristic->setValue(data, sizeof(data));
  }
};

class ColorServerCallbacks : public BLEServerCallbacks {
  void onDisconnect(BLEServer* server) override {
    server->startAdvertising();
  }
};

void startBluetoothColors() {
  BLEDevice::init("Spectrum-BLE");
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ColorServerCallbacks());
  BLEService* service = server->createService(COLOR_SERVICE_UUID);
  BLECharacteristic* command = service->createCharacteristic(
      COLOR_COMMAND_UUID, BLECharacteristic::PROPERTY_WRITE);
  command->setCallbacks(new ColorCommandCallbacks());
  BLECharacteristic* read = service->createCharacteristic(
      COLOR_READ_UUID, BLECharacteristic::PROPERTY_READ);
  read->setCallbacks(new ColorReadCallbacks());
  BLECharacteristic* response = service->createCharacteristic(
      RESPONSE_READ_UUID, BLECharacteristic::PROPERTY_READ);
  response->setCallbacks(new ResponseReadCallbacks());
  service->start();
  BLEAdvertising* advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(COLOR_SERVICE_UUID);
  advertising->setScanResponse(true);
  advertising->start();
  Serial.println("Bluetooth device: Spectrum-BLE");
}
