#include "TimerOta.h"
#include "TimerApp.h"

#include <DNSServer.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <cmath>
#include <sys/time.h>

#include "Schedule.h"
#include "PackedPage.h"

namespace TimerApp {
namespace {

constexpr char taskKey[] = "daily-v1";
constexpr char wifiKey[] = "wifi-v1";
constexpr uint32_t wifiTimeoutMs = 60000;
constexpr uint32_t retryIntervalMs = 20000;
uint32_t lastRetry;
bool savePending = false;
uint32_t saveAttempt;
struct WifiConfig {
    char ssid[33];
    char password[65];
};

Preferences settings;
WebServer web(80);
DNSServer dns;
M5Canvas screen(&M5.Display);
TimerTask tasks[taskLimit]{};
TaskRun runs[taskLimit]{};
WifiConfig pendingWifi{};
SendKey sendKey = nullptr;
uint32_t revision;
uint32_t wifiStarted;
uint32_t lastDraw = UINT32_MAX;
uint32_t apCloseAt = 0;
bool settingsReady = false;
bool setupActive = false;
bool tryingWifi = false;
bool wasConnected = false;
bool wifiFailed = false;
bool screenReady = false;
char setupName[24]{};
uint8_t manualRemaining = 0;
uint32_t manualDue = 0;
char lastAction[48] = "B 键：电源 ×5";

uint32_t epoch() { return static_cast<uint32_t>(time(nullptr)); }

void formatTime(uint32_t seconds, char* buffer, size_t length) {
    snprintf(buffer, length, "%02u:%02u:%02u", unsigned(seconds / 3600),
             unsigned(seconds / 60 % 60), unsigned(seconds % 60));
}

String address() {
    if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
    if (setupActive) return WiFi.softAPIP().toString();
    return "";
}

bool saveTasks(const TimerTask* newTasks) {
    return settingsReady && settings.putBytes(taskKey, newTasks, sizeof(tasks)) == sizeof(tasks);
}

void loadTasks() {
    if (settingsReady && settings.getBytesLength(taskKey) == sizeof(tasks)
        && settings.getBytes(taskKey, tasks, sizeof(tasks)) == sizeof(tasks)) {
        for (auto& task : tasks) {
            if (!validTask(task)) task = {};
        }
        return;
    }
    tasks[0] = {8 * 3600 + 30 * 60, 0, 1, Power, 5};
    tasks[1] = {21 * 3600, 0, 1, Power, 5};
    saveTasks(tasks);
}

void connectWifi(const WifiConfig& credentials) {
    pendingWifi = credentials;
    WiFi.mode(setupActive ? WIFI_AP_STA : WIFI_STA);
    WiFi.disconnect(false, false);
    WiFi.begin(credentials.ssid, credentials.password);
    wifiStarted = lastRetry = millis();
    savePending = false;
    Serial.println("WiFi connection started");
    tryingWifi = true;
    wifiFailed = false;
    wasConnected = false;
    apCloseAt = 0;
}

void updateWifi() {
    const bool connected = WiFi.status() == WL_CONNECTED;
    const uint32_t ms = millis();
    if (connected && !wasConnected) {
        configTzTime("CST-8", "pool.ntp.org", "time.cloudflare.com", "ntp.aliyun.com");
        savePending = pendingWifi.ssid[0] && WiFi.SSID() == pendingWifi.ssid;
        saveAttempt = ms - 5000;
        tryingWifi = false;
        wifiFailed = false;
        if (setupActive) apCloseAt = ms + 15000;
        Serial.printf("WIFI %s\n", address().c_str());
    }
    if (connected && savePending && ms - saveAttempt >= 5000) {
        saveAttempt = ms;
        WifiConfig saved{};
        auto verified = [&]() {
            return settingsReady && settings.getBytesLength(wifiKey) == sizeof(saved)
                && settings.getBytes(wifiKey, &saved, sizeof(saved)) == sizeof(saved)
                && memcmp(&saved, &pendingWifi, sizeof(saved)) == 0;
        };
        if (verified() || (settingsReady && settings.putBytes(wifiKey, &pendingWifi, sizeof(pendingWifi)) == sizeof(pendingWifi) && verified())) {
            savePending = false;
            Serial.println("WiFi credentials verified in NVS");
        } else {
            Serial.println("WiFi NVS save failed, retrying");
        }
    }
    if (wasConnected && !connected) {
        wifiStarted = lastRetry = ms;
        tryingWifi = true;
        apCloseAt = 0;
    }
    wasConnected = connected;
    if (tryingWifi && ms - wifiStarted >= wifiTimeoutMs) {
        tryingWifi = false;
        wifiFailed = true;
        startSetup();
    }
    if (!connected && pendingWifi.ssid[0] && ms - lastRetry >= retryIntervalMs && WiFi.scanComplete() != WIFI_SCAN_RUNNING) {
        lastRetry = ms;
        Serial.printf("WiFi retry status=%d elapsed=%lu ms\n", int(WiFi.status()), (unsigned long)(ms - wifiStarted));
        WiFi.begin(pendingWifi.ssid, pendingWifi.password);
    }
    if (setupActive && !savePending && apCloseAt && untilMillis(apCloseAt, ms) <= 0) {
        dns.stop();
        WiFi.softAPdisconnect(false);
        WiFi.mode(WIFI_STA);
        setupActive = false;
        apCloseAt = 0;
    }
}

struct Execution {
    uint32_t finished;
    uint16_t gap;
    uint8_t key;
    uint8_t count;
    uint8_t manual;
};

constexpr size_t historyLimit = 100;
Execution history[historyLimit]{};
bool manualFailed = false;

void recordSuccess(uint8_t key, uint8_t count, uint16_t gap, bool manual) {
    memmove(history + 1, history, sizeof(history) - sizeof(Execution));
    const uint32_t now = epoch();
    history[0] = {now >= firstValidTime ? now : 0, gap, key, count, uint8_t(manual)};
    if (!settingsReady || settings.putBytes("history-v1", history, sizeof(history)) != sizeof(history)) {
        Serial.println("History save failed");
    }
}

void runTasks() {
    const uint32_t now = epoch();
    const uint32_t ms = millis();
    bool newRun = false;
    for (size_t index = 0; index < taskLimit; ++index) {
        if (startDue(tasks[index], runs[index], now, ms)) newRun = true;
    }
    if (newRun) saveTasks(tasks);

    size_t selected = taskLimit;
    for (size_t index = 0; index < taskLimit; ++index) {
        if (!runs[index].remaining || untilMillis(runs[index].dueMs, ms) > 0) continue;
        if (selected == taskLimit || untilMillis(runs[index].dueMs, runs[selected].dueMs) < 0) selected = index;
    }
    if (selected == taskLimit) return;

    auto& run = runs[selected];
    const auto& task = tasks[selected];
    const unsigned press = task.count - run.remaining + 1;
    const uint32_t started = millis();
    const bool sent = sendKey(static_cast<RemoteKey>(task.key));
    if (!sent) run.failed = true;
    --run.remaining;
    if (!run.remaining && !run.failed) recordSuccess(task.key, task.count, task.gap, false);
    run.dueMs = started + uint32_t(task.gap) * 1000;
    snprintf(lastAction, sizeof(lastAction), "%s %s %u/%u", sent ? "已发送" : "发送失败",
             remoteCodes[task.key].label, press, unsigned(task.count));
    Serial.printf("TIMER %s\n", lastAction);
    lastDraw = UINT32_MAX;
}

void respond(int status, const char* json) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(status, "application/json; charset=utf-8", json);
}

bool actionAllowed() {
    if (web.header("X-StickS3") == "1") return true;
    respond(403, "{\"error\":\"请从设备网页操作\"}");
    return false;
}

bool readNumber(const char* name, uint32_t max, uint32_t& value) {
    const String input = web.arg(name);
    if (!input.length() || input.length() > 10) return false;
    uint64_t result = 0;
    for (size_t i = 0; i < input.length(); ++i) {
        if (input[i] < '0' || input[i] > '9') return false;
        result = result * 10 + (input[i] - '0');
    }
    if (result > max) return false;
    value = static_cast<uint32_t>(result);
    return true;
}

int batteryPercent = -1;

void sampleBattery(uint32_t now)
{
    constexpr uint32_t kSampleIntervalMs = 5000;
    constexpr size_t kWindowSamples = 120000 / kSampleIntervalMs;
    // Zero denotes a missing sample; valid percentages are stored as 1–101.
    static uint8_t samples[kWindowSamples]{};
    static size_t nextSlot = 0;
    static uint32_t nextRead = now;
    if (static_cast<int32_t>(now - nextRead) < 0) {
        return;
    }
    const uint32_t elapsedSlots = (now - nextRead) / kSampleIntervalMs + 1;
    nextRead += elapsedSlots * kSampleIntervalMs;
    const size_t slotsToFill = std::min<size_t>(elapsedSlots, kWindowSamples);
    for (size_t slot = 1; slot < slotsToFill; ++slot) {
        samples[nextSlot] = 0;
        nextSlot = (nextSlot + 1) % kWindowSamples;
    }
    const int level = M5.Power.getBatteryLevel();
    samples[nextSlot] = level >= 0 && level <= 100 ? level + 1 : 0;
    nextSlot = (nextSlot + 1) % kWindowSamples;

    int sum = 0;
    int validSamples = 0;
    for (const uint8_t sample : samples) {
        if (sample) {
            sum += sample - 1;
            ++validSamples;
        }
    }
    batteryPercent = validSamples ? (sum + validSamples / 2) / validSamples : -1;
}

void getState() {
    const uint32_t now = epoch();
    const auto next = nextPress(tasks, runs, now, millis());
    String json;
    json.reserve(2600);
    char item[384];
    snprintf(item, sizeof(item), "{\"version\":\"" TIMER_VERSION "\",\"battery\":%d,\"now\":%lu,\"next\":%lu,\"nextKey\":%u,\"nextCount\":%u,\"nextGap\":%u,"
             "\"revision\":%lu,\"setup\":%s,\"connecting\":%s,\"wifiFailed\":%s,\"connected\":%s,\"ip\":\"%s\",\"last\":\"%s\",\"keys\":[",
             batteryPercent, static_cast<unsigned long>(now >= firstValidTime ? now : 0), static_cast<unsigned long>(next.time),
             unsigned(next.key), unsigned(next.count), unsigned(next.gap), static_cast<unsigned long>(revision),
             setupActive ? "true" : "false", tryingWifi ? "true" : "false", wifiFailed ? "true" : "false",
             wasConnected ? "true" : "false", address().c_str(), lastAction);
    json += item;
    for (uint8_t key = 0; key < KeyCount; ++key) {
        if (key) json += ',';
        json += '"'; json += remoteCodes[key].label; json += '"';
    }
    json += "],\"tasks\":[";
    bool comma = false;
    for (size_t i = 0; i < taskLimit; ++i) {
        const auto& task = tasks[i];
        if (!task.count) continue;
        if (comma) json += ',';
        comma = true;
        snprintf(item, sizeof(item), "{\"id\":%u,\"at\":%lu,\"key\":%u,\"count\":%u,\"gap\":%u}",
                 unsigned(i), static_cast<unsigned long>(task.secondOfDay), unsigned(task.key),
                 unsigned(task.count), unsigned(task.gap));
        json += item;
    }
    json += "]}";
    web.sendHeader("Cache-Control", "no-store");
    web.send(200, "application/json; charset=utf-8", json);
}

void saveTask(bool remove) {
    if (!actionAllowed()) return;
    uint32_t clientRevision, id;
    if (!readNumber("revision", UINT32_MAX, clientRevision) || clientRevision != revision) {
        respond(409, "{\"error\":\"列表已更新，请重试\"}");
        return;
    }
    if (!readNumber("id", taskLimit, id) || (remove && id == taskLimit)) {
        respond(400, "{\"error\":\"任务编号无效\"}");
        return;
    }
    TimerTask replacement{};
    if (!remove) {
        uint32_t at, key, count, gap;
        if (!readNumber("at", daySeconds - 1, at) || !readNumber("key", KeyCount - 1, key)
            || !readNumber("count", 99, count) || !readNumber("gap", 3600, gap)
            || !validTask({at, 0, uint16_t(gap), uint8_t(key), uint8_t(count)})) {
            respond(400, "{\"error\":\"检查时间、次数和间隔。每组任务需在 24 小时内完成。\"}");
            return;
        }
        replacement = {at, 0, uint16_t(gap), uint8_t(key), uint8_t(count)};
    }
    if (id == taskLimit) {
        for (size_t index = 0; index < taskLimit; ++index) {
            if (!tasks[index].count) { id = index; break; }
        }
        if (id == taskLimit) {
            respond(409, "{\"error\":\"最多保存 24 条任务\"}");
            return;
        }
    } else if (!tasks[id].count) {
        respond(404, "{\"error\":\"该任务已删除\"}");
        return;
    }
    if (!remove && tasks[id].secondOfDay == replacement.secondOfDay) replacement.lastDay = tasks[id].lastDay;
    TimerTask updated[taskLimit];
    memcpy(updated, tasks, sizeof(tasks));
    updated[id] = replacement;
    if (!saveTasks(updated)) {
        respond(500, "{\"error\":\"保存失败，列表没有更新\"}");
        return;
    }
    tasks[id] = replacement;
    runs[id] = {};
    ++revision;
    lastDraw = UINT32_MAX;
    respond(200, "{\"ok\":true}");
}

void scanWifi() {
    if (!setupActive || tryingWifi) {
        respond(409, "{}");
        return;
    }
    int count = WiFi.scanComplete();
    if (count == WIFI_SCAN_FAILED && web.hasArg("start")) count = WiFi.scanNetworks(true);
    if (count < 0) {
        respond(count == WIFI_SCAN_RUNNING ? 202 : 503, "{}");
        return;
    }
    // Hex preserves arbitrary SSID bytes without inserting them into JSON strings.
    String result = "[";
    const char digits[] = "0123456789abcdef";
    for (int i = 0; i < count; ++i) {
        String name = WiFi.SSID(i);
        if (!name.length()) continue;
        if (result.length() > 1) result += ',';
        result += '"';
        for (size_t j = 0; j < name.length(); ++j) {
            uint8_t byte = name[j];
            result += digits[byte >> 4];
            result += digits[byte & 15];
        }
        result += '"';
    }
    result += ']';
    WiFi.scanDelete();
    respond(200, result.c_str());
}

void configureWifi() {
    if (!actionAllowed()) return;
    if (!setupActive) {
        respond(409, "{\"error\":\"请先在设备上进入配网\"}");
        return;
    }
    const String ssid = web.arg("ssid");
    const String password = web.arg("password");
    if (!ssid.length() || ssid.length() > 32 || (password.length() && password.length() < 8) || password.length() > 64) {
        respond(400, "{\"error\":\"请检查 Wi‑Fi 名称和密码\"}");
        return;
    }
    WifiConfig credentials{};
    ssid.toCharArray(credentials.ssid, sizeof(credentials.ssid));
    password.toCharArray(credentials.password, sizeof(credentials.password));
    respond(202, "{\"ok\":true}");
    connectWifi(credentials);
}

void syncClock() {
    if (!actionAllowed()) return;
    uint32_t seconds;
    if (epoch() >= firstValidTime) {
        respond(409, "{\"error\":\"设备已有时间\"}");
        return;
    }
    if (!readNumber("epoch", INT32_MAX, seconds) || seconds < firstValidTime) {
        respond(400, "{\"error\":\"手机或电脑时间无效\"}");
        return;
    }
    const timeval value{static_cast<time_t>(seconds), 0};
    settimeofday(&value, nullptr);
    respond(200, "{\"ok\":true}");
}

void getHistory() {
    String json = "[";
    json.reserve(historyLimit * 96);
    for (const auto& entry : history) {
        if (!entry.count || entry.key >= KeyCount) continue;
        if (json.length() > 1) json += ',';
        char row[120];
        snprintf(row, sizeof(row), "{\"time\":%lu,\"key\":\"%s\",\"count\":%u,\"gap\":%u,\"manual\":%u}",
                 static_cast<unsigned long>(entry.finished), remoteCodes[entry.key].label,
                 unsigned(entry.count), unsigned(entry.gap), unsigned(entry.manual));
        json += row;
    }
    json += ']';
    respond(200, json.c_str());
}

void page() {
    web.sendHeader("Cache-Control", "private, no-cache");
    web.sendHeader("Vary", "Accept-Encoding");
    web.sendHeader("ETag", pageTag);
    if (web.header("If-None-Match") == pageTag) {
        web.send(304);
        return;
    }
    String encodings = web.header("Accept-Encoding");
    encodings.toLowerCase();
    if (encodings.indexOf("gzip") >= 0 && encodings.indexOf(';') < 0) {
        web.sendHeader("Content-Encoding", "gzip");
        web.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char*>(gzipPage), sizeof(gzipPage));
    } else {
        web.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char*>(plainPage), sizeof(plainPage));
    }
}

}  // namespace

void startSetup() {
    if (setupActive) return;
    WiFi.mode(WIFI_AP_STA);
    setupActive = WiFi.softAP(setupName);
    if (setupActive) {
        dns.start(53, "*", WiFi.softAPIP());
        Serial.printf("SETUP %s http://%s\n", setupName, WiFi.softAPIP().toString().c_str());
    }
    lastDraw = UINT32_MAX;
}

static bool networkStarted = false;
void begin(SendKey send, bool network) {
    sendKey = send;
    revision = esp_random();
    settingsReady = settings.begin("ir-timer", false);
    loadTasks();
    // Older firmware stored only the first 20 entries, newest first.
    const size_t historyBytes = settingsReady ? settings.getBytesLength("history-v1") : 0;
    if (historyBytes == sizeof(history) || historyBytes == 20 * sizeof(Execution)) {
        settings.getBytes("history-v1", history, historyBytes);
    }
    screen.setColorDepth(8);
    screenReady = screen.createSprite(M5.Display.width(), M5.Display.height()) != nullptr;
    snprintf(setupName, sizeof(setupName), "StickIR-%04X", unsigned(ESP.getEfuseMac() >> 32) & 0xffff);
    if (network) startNetwork();
}

void startNetwork() {
    if (networkStarted) return;
    networkStarted = true;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    const char* headers[] = {"X-StickS3", "X-Ota-Token", "Accept-Encoding", "If-None-Match", "X-Firmware-Size"};
    web.collectHeaders(headers, 5);
    timerOtaInstallRoutes(web);
    web.on("/", HTTP_GET, page);
    web.on("/upgrade", HTTP_GET, [] {
        web.sendHeader("Cache-Control", "no-cache");
        web.send_P(200, "text/html; charset=utf-8", upgradePage);
    });
    web.on("/history", HTTP_GET, [] {
        web.sendHeader("Cache-Control", "no-cache");
        web.send_P(200, "text/html; charset=utf-8", historyPage);
    });
    web.on("/api/history", HTTP_GET, getHistory);
    web.on("/api/state", HTTP_GET, getState);
    web.on("/api/task", HTTP_POST, [] { saveTask(false); });
    web.on("/api/delete", HTTP_POST, [] { saveTask(true); });
    web.on("/api/scan", HTTP_GET, scanWifi);
    web.on("/api/wifi", HTTP_POST, configureWifi);
    web.on("/api/clock", HTTP_POST, syncClock);
    web.onNotFound([] {
        if (setupActive && web.method() == HTTP_GET && !web.uri().startsWith("/api/")) {
            web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
            web.send(302);
        } else {
            respond(404, "{\"error\":\"页面不存在\"}");
        }
    });
    WifiConfig saved{};
    if (settingsReady && settings.getBytesLength(wifiKey) == sizeof(saved)
        && settings.getBytes(wifiKey, &saved, sizeof(saved)) == sizeof(saved)
        && saved.ssid[0] && saved.ssid[32] == '\0' && saved.password[64] == '\0') {
        Serial.println("WiFi credentials loaded from NVS");
        connectWifi(saved);
    } else {
        Serial.println("WiFi credentials unavailable in NVS");
        startSetup();
    }
    web.begin();
}

void startPowerBurst() {
    if (manualRemaining) return;
    manualFailed = false;
    manualRemaining = 5;
    manualDue = millis();
}

void update() {
    sampleBattery(millis());
    const uint32_t nowMs = millis();
    if (manualRemaining && static_cast<int32_t>(nowMs - manualDue) >= 0) {
        manualDue = nowMs + 1000;
        const bool sent = sendKey(Power);
        if (!sent) manualFailed = true;
        --manualRemaining;
        if (!manualRemaining && !manualFailed) recordSuccess(Power, 5, 1, true);
        snprintf(lastAction, sizeof(lastAction), "%s 电源 %u/5", sent ? "手动发送" : "发送失败", unsigned(5 - manualRemaining));
        Serial.printf("MANUAL %s\n", lastAction);
        lastDraw = UINT32_MAX;
    }
    runTasks();
    if (!networkStarted) return;
    if (setupActive) dns.processNextRequest();
    web.handleClient();
    updateWifi();
}

uint32_t sleepSeconds() {
    if (manualRemaining || timerOtaActive()) return 0;
    for (const auto& run : runs) if (run.remaining) return 0;
    const uint32_t now = epoch();
    const auto next = nextPress(tasks, runs, now, millis());
    if (!next.time) return 300;
    if (next.time <= now + 7) return 0;
    return std::min<uint32_t>(300, next.time - now - 6);
}

void draw() {
    const uint32_t ms = millis();
    if (lastDraw != UINT32_MAX && ms - lastDraw < 900) return;
    lastDraw = ms;
    auto& display = screenReady ? static_cast<lgfx::LGFXBase&>(screen) : static_cast<lgfx::LGFXBase&>(M5.Display);
    const uint32_t now = epoch();
    const auto next = nextPress(tasks, runs, now, ms);
    char current[12] = "--:--:--";
    char following[12] = "--:--:--";
    if (now >= firstValidTime) formatTime((now + chinaOffset) % daySeconds, current, sizeof(current));
    if (next.time) formatTime((next.time + chinaOffset) % daySeconds, following, sizeof(following));

    display.fillScreen(0x0842);
    display.fillRoundRect(3, 89, display.width() - 6, 45, 7, 0x10e5);
    display.drawFastHLine(9, 40, display.width() - 18, 0x2228);
    constexpr int cx = 161, cy = 20, radius = 16;
    constexpr float turn = 6.2831853f;
    display.drawCircle(cx, cy, radius, 0x452e);
    for (int tick = 0; tick < 12; ++tick) {
        float angle = tick * turn / 12;
        display.drawPixel(cx + lroundf(14 * sinf(angle)), cy - lroundf(14 * cosf(angle)), TFT_CYAN);
    }
    if (now >= firstValidTime) {
        const uint32_t local = now + chinaOffset;
        auto hand = [&](float phase, int length, uint16_t color) {
            display.drawLine(cx, cy, cx + lroundf(length * sinf(turn * phase)),
                             cy - lroundf(length * cosf(turn * phase)), color);
        };
        hand((local % 43200) / 43200.f, 8, TFT_WHITE);
        hand((local % 3600) / 3600.f, 12, TFT_CYAN);
        hand((local % 60) / 60.f, 14, 0xfd68);
        display.fillCircle(cx, cy, 1, TFT_WHITE);
    }
    display.setFont(&fonts::efontCN_16);
    display.setTextSize(1);
    display.setTextColor(TFT_WHITE);
    display.setTextSize(2);
    display.setCursor(9, 5);
    display.print(current);
    display.setTextSize(1);
    char battery[8] = "--%";
    if (batteryPercent >= 0) snprintf(battery, sizeof(battery), "%d%%", batteryPercent);
    display.setTextColor(batteryPercent >= 0 && batteryPercent <= 20 ? 0xfd68 : TFT_CYAN);
    display.drawString(battery, display.width() - display.textWidth(battery) - 6, 11);
    display.setTextColor(TFT_WHITE);
    display.setCursor(9, 44);
    if (next.time) {
        display.printf("%s %s %s×%u", shanghaiDay(next.time) == shanghaiDay(now) ? "下次" : "明天",
                       following, remoteCodes[next.key].label, unsigned(next.count));
    } else {
        display.print(now < firstValidTime ? "等待网络校时" : "没有定时任务");
    }
    display.setCursor(9, 68);
    display.setTextColor(0xfdf1);
    display.print(lastAction);
    display.setTextColor(TFT_CYAN);
    display.setCursor(9, 94);
    if (WiFi.status() == WL_CONNECTED) {
        String name = WiFi.SSID();
        const int width = display.textWidth(name.c_str());
        if (width > display.width() - 18) {
            int offset = (ms / 100) % (width + 32);
            display.drawString(name.c_str(), 9 - offset, 94);
            display.drawString(name.c_str(), 9 - offset + width + 32, 94);
        } else display.print(name);
        display.setCursor(9, 114);
        display.print(address());
    }
    else if (setupActive) display.printf("搜索热点名称 %s", setupName);
    else display.print("正在连接 Wi-Fi");
    const char* contact = "联系人：吴涛";
    display.drawString(contact, display.width() - display.textWidth(contact) - 7, 114);
    if (screenReady) screen.pushSprite(0, 0);
}

void printStatus() {
    uint32_t count = 0;
    for (const auto& task : tasks) if (task.count) ++count;
    Serial.printf("TIMER_STATE tasks=%lu clock=%lu setup=%d ssid=%s ip=%s\n", static_cast<unsigned long>(count),
                  static_cast<unsigned long>(epoch()), setupActive, setupName, address().c_str());
}

}  // namespace TimerApp
