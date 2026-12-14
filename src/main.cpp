#include <M5Unified.h>
#include <driver/gpio.h>
#include <driver/rmt.h>
#include <esp_check.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include <WiFi.h>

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

constexpr uint8_t pmicAddress = 0x6e;
constexpr uint8_t bootStatusReg = 0x48;
constexpr uint32_t bootRestartMs = 1500;
bool bootPressed = false;

void pollBootRestart(uint32_t now) {
    static uint32_t lastPoll, pressedAt;
    if (now - lastPoll < 25) return;
    lastPoll = now;
    uint8_t status;
    if (!M5.In_I2C.readRegister(pmicAddress, bootStatusReg, &status, 1, 100000)) return;
    const bool pressed = status & 1;
    if (pressed && !bootPressed) pressedAt = now;
    if (!pressed && bootPressed && now - pressedAt >= bootRestartMs) ESP.restart();
    bootPressed = pressed;
}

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
    M5.Power.setExtOutput(false);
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

constexpr uint64_t buttonMask = (1ULL << 11) | (1ULL << 12);
RTC_DATA_ATTR bool manualSleep = false;
bool lit = true;
bool usbPower = true;
bool wakeBHeld = false;
uint32_t wakeBStart;
uint8_t brightness;
uint32_t lastInput, lastVoltage, networkUntil;

void illuminate() {
    lastInput = millis();
    if (lit) return;
    M5.Display.wakeup();
    M5.Display.setBrightness(brightness);
    lit = true;
}

void blank() {
    M5.Display.setBrightness(0);
    M5.Display.sleep();
    lit = false;
}

}  // namespace

void showUpdateProgress(int percent) {
    illuminate();
    auto& lcd = M5.Display;
    if (percent <= 0 || percent >= 100) {
        lcd.fillScreen(0x0842);
        lcd.setFont(&fonts::efontCN_16);
        lcd.setTextSize(1);
        lcd.setTextColor(TFT_WHITE);
        const char* title = "正在写入固件";
        if (percent < 0) title = "升级失败";
        if (percent == 100) title = "正在校验固件";
        if (percent > 100) title = "升级成功，正在重启";
        lcd.drawCenterString(title, 120, 12);
        if (percent < 0) {
            delay(1200);
            return;
        }
        lcd.drawRoundRect(19, 97, 202, 12, 3, TFT_CYAN);
    }
    const int value = percent > 100 ? 100 : percent;
    char text[8];
    snprintf(text, sizeof(text), "%d%%", value);
    lcd.fillRect(75, 43, 90, 36, 0x0842);
    lcd.setTextSize(2);
    lcd.setTextColor(TFT_CYAN);
    lcd.drawCenterString(text, 120, 44);
    lcd.fillRect(21, 99, value * 198 / 100, 8, TFT_CYAN);
}

void setup() {
    const auto cause = esp_sleep_get_wakeup_cause();
    const uint64_t wakeButtons = esp_sleep_get_ext1_wakeup_status();
    rtc_gpio_deinit(GPIO_NUM_11);
    rtc_gpio_deinit(GPIO_NUM_12);
    Serial.begin(115200);
    M5.begin();
    // M5PM1 clears click flags unless an IRQ output is assigned.
    constexpr uint8_t disableSingleReset = 0x01;
    constexpr uint8_t downloadAfterFourSeconds = 0x18;
    auto& pmic = M5.Power.M5pm1;
    if (!pmic.setGPIOFunction(m5::M5PM1_Class::gpio1, m5::M5PM1_Class::irq)
        || !M5.In_I2C.bitOn(pmicAddress, 0x49, disableSingleReset | downloadAfterFourSeconds, 100000)) {
        Serial.println("BOOT key configuration failed");
    }
    M5.BtnA.setHoldThresh(1500);
    M5.Display.setRotation(1);
    M5.Speaker.end();
    brightness = M5.Display.getBrightness();
    M5.Power.setExtOutput(false);
    txReady = initRmt() == ESP_OK;
    usbPower = M5.Power.getVBUSVoltage() >= 4000;
    const bool periodic = cause == ESP_SLEEP_WAKEUP_TIMER;
    if (cause == ESP_SLEEP_WAKEUP_EXT1 && (wakeButtons & (1ULL << 11))) manualSleep = false;
    if (manualSleep || (periodic && !usbPower)) blank();
    const bool network = !manualSleep && (usbPower || !periodic || time(nullptr) < 1704067200);
    TimerApp::begin(sendReference, network);
    lastInput = millis();
    networkUntil = lastInput + (network && (!periodic || time(nullptr) < 1704067200) ? 90000 : 0);
    if (cause == ESP_SLEEP_WAKEUP_EXT1 && (wakeButtons & (1ULL << 12))) {
        wakeBHeld = digitalRead(12) == LOW;
        wakeBStart = millis();
        if (!wakeBHeld) TimerApp::startPowerBurst();
    }
}

void loop() {
    M5.update();
    const uint32_t now = millis();
    if (!manualSleep && (M5.BtnA.wasPressed() || M5.BtnB.wasPressed())) illuminate();
    if (M5.BtnA.wasHold()) {
        manualSleep = true;
        networkUntil = now;
        blank();
    } else if (M5.BtnA.wasClicked()) {
        manualSleep = false;
        illuminate();
        TimerApp::startNetwork();
        networkUntil = now + 90000;
    }
    pollBootRestart(now);
    if (M5.BtnB.wasReleased() || (wakeBHeld && digitalRead(12) == HIGH && !M5.BtnB.isPressed())) {
        if (!manualSleep) illuminate();
        if (M5.BtnB.wasReleaseFor(3000) || (wakeBHeld && now - wakeBStart >= 3000)) {
            manualSleep = false;
            illuminate();
            TimerApp::startNetwork();
            TimerApp::startSetup();
            networkUntil = now + 180000;
        } else if (!timerOtaActive()) {
            TimerApp::startPowerBurst();
        }
        wakeBHeld = false;
    }
    if (Serial.read() == '?') TimerApp::printStatus();
    TimerApp::update();
    if (now - lastVoltage >= 1000) {
        lastVoltage = now;
        const bool powered = M5.Power.getVBUSVoltage() >= 4000;
        if (!manualSleep && powered && !usbPower) {
            illuminate();
            TimerApp::startNetwork();
        }
        if (!powered && usbPower) {
            lastInput = now;
            networkUntil = now;
        }
        usbPower = powered;
    }
    if (lit && !usbPower && millis() - lastInput >= 10000 && !M5.BtnA.isPressed() && !M5.BtnB.isPressed()) blank();
    if (lit) TimerApp::draw();
    if (!lit && (manualSleep || (!usbPower && int32_t(now - networkUntil) >= 0))
        && !bootPressed && !M5.BtnA.isPressed() && digitalRead(11) && digitalRead(12)) {
        const uint32_t seconds = TimerApp::sleepSeconds();
        if (seconds && esp_sleep_enable_ext1_wakeup(buttonMask, ESP_EXT1_WAKEUP_ANY_LOW) == ESP_OK
            && esp_sleep_enable_timer_wakeup(uint64_t(seconds) * 1000000) == ESP_OK) {
            WiFi.mode(WIFI_OFF);
            M5.Power.setExtOutput(false);
            esp_deep_sleep_start();
        }
    }
    delay(5);
}
