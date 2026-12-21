#include <Arduino.h>
#include <FastLED.h>
#include <driver/i2s_std.h>
#include <driver/gpio.h>
#include <math.h>
#include <string.h>

// Pixel numbers in the band mapping are zero-based internally.
constexpr int LED_PIN = 4;
constexpr int STRING_LED_PIN = 9;
constexpr int NUM_BANDS = 20;
constexpr int NUM_LEDS = 50;
// Bands are numbered 1–20 for the user. Odd bands get three pixels.
constexpr int bandSize(int band) { return band % 2 == 0 ? 3 : 2; }
constexpr int bandOffset(int band) { return (band / 2) * 5 + (band % 2 ? 3 : 0); }
constexpr uint8_t LED_BRIGHTNESS = 32;
// RGB hex colors in low-to-high frequency order. Change any 0xRRGGBB value.
constexpr uint32_t DEFAULT_BAND_COLORS[NUM_BANDS] = {
  0x804000, //  1 Dark burnt orange
  0x995000, //  2 Copper
  0xB36500, //  3 Amber orange
  0xBF8000, //  4 Golden orange
  0xA6A600, //  5 Olive gold

  0x66CC00, //  6 Yellow-green
  0x33E600, //  7 Lime green
  0x00FF00, //  8 Green
  0xFF3800, //  9 Red-orange
  0x008800, // 10 Dark green

  0x009900, // 11 Dark green
  0x33FF00, // 12 Bright green
  0x66FF00, // 13 Lime
  0x99FF00, // 14 Neon lime
  0xBFFF00, // 15 Yellow-lime

  0xDFFF00, // 16 Chartreuse
  0xEEFF00, // 17 Lemon lime
  0xFFFF00, // 18 Bright yellow
  0xFFFF00, // 19 Bright yellow
  0xFFFF00  // 20 Bright yellow
};
uint32_t bandColors[NUM_BANDS];
constexpr float SUSTAIN_GAIN = 0.55f;
constexpr float TRANSIENT_GAIN = 0.90f;
constexpr float BASELINE_SECONDS = 0.75f;

// ESP32 supplies the PCM1808 system, bit and word clocks.
constexpr int BCK_PIN = 5;
constexpr int LRCK_PIN = 6;
constexpr int DATA_IN_PIN = 7;
constexpr int MCLK_PIN = 8;
constexpr int SAMPLE_RATE = 48000;
constexpr int FFT_SIZE = 8192;
constexpr int HOP_SIZE = FFT_SIZE / 2;
constexpr int READ_FRAMES = 128;
constexpr float MIN_HZ = 30.0f, MAX_HZ = 16000.0f;
constexpr float FLOOR_DB = -48.0f, FULL_SCALE_DB = -6.0f;
constexpr float DEFAULT_ATTACK = 1.0f, DEFAULT_RELEASE = 0.7f;
float attack = DEFAULT_ATTACK, release = DEFAULT_RELEASE;
uint8_t outputMask = 3; // bit 0 = box, bit 1 = string
constexpr float PI_F = 3.14159265358979323846f;
#include "PhoneColors.h"
#include "BluetoothColors.h"
i2s_chan_handle_t audioRx = nullptr;

CRGB leds[NUM_LEDS];
CRGB boxOutput[NUM_LEDS], stringOutput[NUM_LEDS];
void showOutputs() {
  for (int i = 0; i < NUM_LEDS; ++i) {
    boxOutput[i] = (outputMask & 1) ? leds[i] : CRGB::Black;
    stringOutput[i] = (outputMask & 2) ? leds[i] : CRGB::Black;
  }
  FastLED.show();
}
void clearOutputs() {
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  showOutputs();
}
int pixelForSlot[NUM_LEDS];
float baseline[NUM_BANDS] = {}, levels[NUM_BANDS] = {};
float leftSamples[FFT_SIZE], rightSamples[FFT_SIZE];
float realPart[FFT_SIZE], imagPart[FFT_SIZE], hann[FFT_SIZE];
float leftPower[FFT_SIZE / 2 + 1], boundaries[NUM_BANDS + 1];
int32_t inputWords[READ_FRAMES * 2];
float windowSum = 0.0f;
uint32_t lastUpdate = 0, lastReport = 0;
bool haveWindow = false;

bool startAudio() {
  i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  channel.dma_desc_num = 6;
  channel.dma_frame_num = READ_FRAMES;
  if (i2s_new_channel(&channel, nullptr, &audioRx) != ESP_OK) return false;

  i2s_std_config_t cfg = {};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
  cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
      I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = (gpio_num_t)MCLK_PIN;
  cfg.gpio_cfg.bclk = (gpio_num_t)BCK_PIN;
  cfg.gpio_cfg.ws = (gpio_num_t)LRCK_PIN;
  cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  cfg.gpio_cfg.din = (gpio_num_t)DATA_IN_PIN;
  if (i2s_channel_init_std_mode(audioRx, &cfg) != ESP_OK ||
      i2s_channel_enable(audioRx) != ESP_OK) {
    i2s_del_channel(audioRx);
    audioRx = nullptr;
    return false;
  }
  // Enable pad readback without changing the I2S output routing.
  gpio_input_enable((gpio_num_t)MCLK_PIN);
  gpio_input_enable((gpio_num_t)BCK_PIN);
  gpio_input_enable((gpio_num_t)LRCK_PIN);
  gpio_input_enable((gpio_num_t)DATA_IN_PIN);
  return true;
}

// Sample the physical pads at the ESP32. This detects observed activity,
// not clock frequency or continuity at the ADC end of a jumper.
void reportPinActivity() {
  const gpio_num_t pins[] = {
    (gpio_num_t)MCLK_PIN, (gpio_num_t)BCK_PIN,
    (gpio_num_t)LRCK_PIN, (gpio_num_t)DATA_IN_PIN
  };
  const char* names[] = {"SCK", "BCK", "LRC", "OUT"};
  uint8_t seen[4] = {};
  for (int n = 0; n < 20000; ++n) {
    for (int i = 0; i < 4; ++i)
      seen[i] |= 1u << gpio_get_level(pins[i]);
  }
  for (int i = 0; i < 4; ++i)
    Serial.printf("%s(GPIO%d)=%s ", names[i], (int)pins[i],
      seen[i] == 3 ? "toggling" : seen[i] == 2 ? "high" : "low");
  Serial.println();
}

void prepareAnalysis() {
  for (int i = 0; i < FFT_SIZE; ++i) {
    hann[i] = 0.5f * (1.0f - cosf(2.0f * PI_F * i / (FFT_SIZE - 1)));
    windowSum += hann[i];
  }
  for (int b = 0; b <= NUM_BANDS; ++b) {
    boundaries[b] = MIN_HZ * powf(MAX_HZ / MIN_HZ, (float)b / NUM_BANDS);
  }
}

// Read interleaved stereo I2S. Assumes 24-bit PCM in 32-bit I2S slots.
bool readFrames(int start, int count) {
  int done = 0;
  while (done < count) {
    int n = min(READ_FRAMES, count - done);
    size_t bytes = 0;
    esp_err_t err = i2s_channel_read(audioRx, inputWords, n * 2 * sizeof(int32_t),
                                    &bytes, 250);
    if (err != ESP_OK || bytes == 0 || bytes % (2 * sizeof(int32_t)) != 0) return false;
    int frames = bytes / (2 * sizeof(int32_t));
    for (int i = 0; i < frames; ++i) {
      leftSamples[start + done + i] = inputWords[2 * i] / 2147483648.0f;
      rightSamples[start + done + i] = inputWords[2 * i + 1] / 2147483648.0f;
    }
    done += frames;
  }
  return true;
}

// In-place radix-2 FFT, using the same workspace for each stereo channel.
void transform(const float *samples) {
  for (int i = 0; i < FFT_SIZE; ++i) {
    realPart[i] = samples[i] * hann[i];
    imagPart[i] = 0.0f;
  }
  for (int i = 1, j = 0; i < FFT_SIZE; ++i) {
    int bit = FFT_SIZE >> 1;
    while (j & bit) { j ^= bit; bit >>= 1; }
    j ^= bit;
    if (i < j) {
      float t = realPart[i]; realPart[i] = realPart[j]; realPart[j] = t;
      t = imagPart[i]; imagPart[i] = imagPart[j]; imagPart[j] = t;
    }
  }
  for (int len = 2; len <= FFT_SIZE; len <<= 1) {
    float angle = -2.0f * PI_F / len;
    float stepR = cosf(angle), stepI = sinf(angle);
    for (int base = 0; base < FFT_SIZE; base += len) {
      float wr = 1.0f, wi = 0.0f;
      for (int j = 0; j < len / 2; ++j) {
        int a = base + j, b = a + len / 2;
        float tr = wr * realPart[b] - wi * imagPart[b];
        float ti = wr * imagPart[b] + wi * realPart[b];
        realPart[b] = realPart[a] - tr; imagPart[b] = imagPart[a] - ti;
        realPart[a] += tr; imagPart[a] += ti;
        float nextR = wr * stepR - wi * stepI;
        wi = wr * stepI + wi * stepR; wr = nextR;
      }
    }
  }
}

float binPower(int bin) {
  float scale = (bin == 0 || bin == FFT_SIZE / 2) ? 1.0f : 2.0f;
  scale /= windowSum;
  return (realPart[bin] * realPart[bin] + imagPart[bin] * imagPart[bin]) * scale * scale;
}


void preparePixelMapping() {
  for (int i = 0; i < NUM_LEDS; ++i) pixelForSlot[i] = i;
  // Fixed seed keeps the layout the same after every restart.
  uint32_t state = 137;
  for (int i = NUM_LEDS - 1; i > 0; --i) {
    state = state * 1664525u + 1013904223u;
    int j = (state >> 8) % (i + 1);
    int temp = pixelForSlot[i];
    pixelForSlot[i] = pixelForSlot[j];
    pixelForSlot[j] = temp;
  }
}

CRGB bandColor(int band, uint8_t intensity) {
  uint32_t hex = bandColors[band];
  CRGB color((hex >> 16) & 255, (hex >> 8) & 255, hex & 255);
  color.nscale8_video(intensity);
  return color;
}


void renderSpectrum() {
  // Report the input level before FFT processing to distinguish silent ADC
  // data from a working audio signal. Limit reporting to every two seconds.
  uint32_t reportTime = millis();
  bool report = reportTime - lastReport >= 2000;
  float peakLeft = 0.0f, peakRight = 0.0f;
  if (report) {
    for (int i = 0; i < FFT_SIZE; ++i) {
      peakLeft = fmaxf(peakLeft, fabsf(leftSamples[i]));
      peakRight = fmaxf(peakRight, fabsf(rightSamples[i]));
    }
  }
  transform(leftSamples);
  for (int k = 0; k <= FFT_SIZE / 2; ++k) leftPower[k] = binPower(k);
  transform(rightSamples);

  uint32_t now = millis();
  float dt = lastUpdate ? (now - lastUpdate) / 1000.0f : 0.1f;
  lastUpdate = now;
  float follow = 1.0f - expf(-dt / BASELINE_SECONDS);
  for (int band = 0; band < NUM_BANDS; ++band) {
    int first = max(1, (int)ceilf(boundaries[band] * FFT_SIZE / SAMPLE_RATE));
    int end = min(FFT_SIZE / 2 + 1, (int)ceilf(boundaries[band + 1] * FFT_SIZE / SAMPLE_RATE));
    float peakPower = 0.0f;
    for (int k = first; k < end; ++k)
      peakPower = fmaxf(peakPower, 0.5f * (leftPower[k] + binPower(k)));
    float db = peakPower > 0.0f ? 10.0f * log10f(peakPower) : FLOOR_DB;
    float target = 255.0f * constrain((db - FLOOR_DB) / (FULL_SCALE_DB - FLOOR_DB), 0.0f, 1.0f);
    float coefficient = target > levels[band] ? attack : release;
    levels[band] += coefficient * (target - levels[band]);
    float rise = fmaxf(0.0f, levels[band] - baseline[band]);
    float brightness = fminf(255.0f, SUSTAIN_GAIN * levels[band] + TRANSIENT_GAIN * rise);
    baseline[band] += follow * (levels[band] - baseline[band]);
    for (int p = 0; p < bandSize(band); ++p) {
      int pixel = pixelForSlot[bandOffset(band) + p];
      leds[pixel] = bandColor(band, (uint8_t)brightness);
    }
  }
  showOutputs();
  if (report) {
    reportPinActivity();
    Serial.printf("PCM peak L=%.4f (%.1f dBFS) R=%.4f (%.1f dBFS)\n",
      peakLeft, 20.0f * log10f(fmaxf(peakLeft, 0.000001f)),
      peakRight, 20.0f * log10f(fmaxf(peakRight, 0.000001f)));
    lastReport = reportTime;
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("Spectrum BLE build 2 - Wi-Fi disabled, reduced audio DMA");
  startPhoneColors();
  startBluetoothColors();
  FastLED.addLeds<WS2811, LED_PIN, RGB>(boxOutput, NUM_LEDS);
  FastLED.addLeds<WS2811, STRING_LED_PIN, RGB>(stringOutput, NUM_LEDS);
  FastLED.setBrightness(LED_BRIGHTNESS);
  preparePixelMapping();
  for (int band = 0; band < NUM_BANDS; ++band)
    for (int p = 0; p < bandSize(band); ++p)
      leds[pixelForSlot[bandOffset(band) + p]] = bandColor(band, 255);
  showOutputs();
  delay(2000);
  clearOutputs();
  prepareAnalysis();
  if (!startAudio()) {
    Serial.println("I2S setup failed. Check clock and pin settings.");
    while (true) delay(1000);
  }
}

void loop() {
  if (ENABLE_WIFI_CONTROLS) colorServer.handleClient();
  if (!haveWindow) {
    if (!readFrames(0, FFT_SIZE)) {
      clearOutputs();
      for (int b = 0; b < NUM_BANDS; ++b) levels[b] = baseline[b] = 0;
      lastUpdate = 0;
      if (millis() - lastReport > 2000) {
        Serial.println("No I2S frames. Check ADC power, SCK, BCK and LRC.");
        lastReport = millis();
      }
      delay(50);
      return;
    }
    haveWindow = true;
  } else {
    memmove(leftSamples, leftSamples + HOP_SIZE, (FFT_SIZE - HOP_SIZE) * sizeof(float));
    memmove(rightSamples, rightSamples + HOP_SIZE, (FFT_SIZE - HOP_SIZE) * sizeof(float));
    if (!readFrames(FFT_SIZE - HOP_SIZE, HOP_SIZE)) {
      haveWindow = false;
      clearOutputs();
      return;
    }
  }
  renderSpectrum();
}
