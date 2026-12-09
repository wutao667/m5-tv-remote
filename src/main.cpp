#include <M5Unified.h>
#include <driver/gpio.h>
#include <driver/rmt.h>
#include <esp_check.h>

#include "TimerApp.h"
#include "TimerOta.h"

namespace {

constexpr gpio_num_t irTxPin = GPIO_NUM_46;
constexpr rmt_channel_t txChannel = RMT_CHANNEL_0;
constexpr uint8_t clockDivider = 160;  // 80 MHz APB, 2 us per tick.
constexpr uint16_t tickUs = 2;
constexpr uint32_t carrierHz = 38000;
constexpr size_t referenceFrameItems = 12;
constexpr size_t maxReferenceRepeats = 8;
constexpr size_t txMemoryBlocks = 3;
static_assert(referenceFrameItems * maxReferenceRepeats < txMemoryBlocks * SOC_RMT_MEM_WORDS_PER_CHANNEL,
              "The reference waveform and its stop symbol must fit in TX memory");

bool txReady = false;

esp_err_t initRmt() {
    rmt_config_t tx = RMT_DEFAULT_CONFIG_TX(irTxPin, txChannel);
    tx.clk_div = clockDivider;
    tx.mem_block_num = txMemoryBlocks;
    tx.tx_config.carrier_en = true;
    tx.tx_config.carrier_freq_hz = carrierHz;
    tx.tx_config.carrier_duty_percent = 33;
    tx.tx_config.carrier_level = RMT_CARRIER_LEVEL_HIGH;
    tx.tx_config.idle_level = RMT_IDLE_LEVEL_LOW;
    ESP_RETURN_ON_ERROR(rmt_config(&tx), "IR", "TX config");
    return rmt_driver_install(txChannel, 0, 0);
}

bool transmit(const rmt_item32_t* items, size_t count, const char* label) {
    const esp_err_t result = txReady && M5.Power.setExtOutput(true)
        ? rmt_write_items(txChannel, items, count, true) : ESP_ERR_INVALID_STATE;
    Serial.printf("TX %s items=%u carrier=%u status=%s ext5v=%d\n", label,
                  static_cast<unsigned>(count), static_cast<unsigned>(carrierHz),
                  esp_err_to_name(result), M5.Power.getExtOutput());
    return result == ESP_OK;
}

bool sendReference(RemoteKey key) {
    const auto& code = remoteCodes[key];
    rmt_item32_t items[referenceFrameItems * maxReferenceRepeats]{};
    const size_t count = referenceFrameItems * code.frames;
    for (size_t index = 0; index < count; ++index) {
        const size_t pulse = index % referenceFrameItems;
        items[index].level0 = 1;
        items[index].duration0 = (pulse == 0 ? 1000 : 560) / tickUs;
        items[index].level1 = 0;
        items[index].duration1 = (pulse == referenceFrameItems - 1 ? 12500 : code.spacesUs[pulse]) / tickUs;
    }
    return transmit(items, count, code.label);
}

}  // namespace

void setup() {
    Serial.begin(115200);
    M5.begin();
    M5.Display.setRotation(1);
    M5.Speaker.end();
    M5.Power.setExtOutput(true);
    txReady = initRmt() == ESP_OK;
    TimerApp::begin(sendReference);
}

void loop() {
    M5.update();
    if (M5.BtnA.wasPressed()) TimerApp::startPowerBurst();
    if (M5.BtnB.wasReleaseFor(3000)) TimerApp::startSetup();
    else if (M5.BtnB.wasReleased()) timerOtaConfirmButton();
    if (Serial.read() == '?') {
        Serial.printf("STICKS3_IR timer tx=%d\n", txReady);
        TimerApp::printStatus();
    }
    TimerApp::update();
    TimerApp::draw();
    delay(5);
}
