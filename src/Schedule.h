#pragma once

#include <stddef.h>
#include <stdint.h>

#include "RemoteCodes.h"

constexpr size_t taskLimit = 24;
constexpr uint32_t daySeconds = 86400;
constexpr uint32_t chinaOffset = 8 * 3600;
constexpr uint32_t firstValidTime = 1704067200;

struct TimerTask {
    uint32_t secondOfDay;
    uint32_t lastDay;
    uint16_t gap;
    uint8_t key;
    uint8_t count;  // A zero count marks a free slot.
};

struct TaskRun {
    uint32_t dueMs;
    uint8_t remaining;
    bool failed;
};

struct NextPress {
    uint32_t time;
    uint8_t key;
    uint8_t count;
    uint16_t gap;
};

inline bool validTask(const TimerTask& task) {
    return task.count >= 1 && task.count <= 99 && task.key < KeyCount && task.secondOfDay < daySeconds
        && task.gap >= 1 && task.gap <= 3600 && uint32_t(task.count - 1) * task.gap < daySeconds;
}

inline uint32_t shanghaiDay(uint32_t now) {
    return (now + chinaOffset) / daySeconds;
}

inline uint32_t occurrence(const TimerTask& task, uint32_t day) {
    return day * daySeconds - chinaOffset + task.secondOfDay;
}

inline bool startDue(TimerTask& task, TaskRun& run, uint32_t now, uint32_t ms) {
    if (now < firstValidTime || !validTask(task) || run.remaining) return false;
    const uint32_t day = shanghaiDay(now);
    const uint32_t at = occurrence(task, day);
    if (day <= task.lastDay || now < at || now - at > 2) return false;
    task.lastDay = day;
    run = {ms, task.count, false};
    return true;
}

inline int32_t untilMillis(uint32_t due, uint32_t now) {
    return static_cast<int32_t>(due - now);
}

inline NextPress nextPress(const TimerTask* tasks, const TaskRun* runs, uint32_t now, uint32_t ms) {
    NextPress best{};
    if (now < firstValidTime) return best;
    const uint32_t today = shanghaiDay(now);
    for (size_t index = 0; index < taskLimit; ++index) {
        const auto& task = tasks[index];
        const auto& run = runs[index];
        if (!validTask(task)) continue;
        uint32_t at = occurrence(task, today);
        if (at < now || task.lastDay >= today) {
            const uint32_t nextDay = task.lastDay >= today ? task.lastDay + 1 : today + 1;
            at = occurrence(task, nextDay);
        }
        uint8_t count = task.count;
        if (run.remaining) {
            const int32_t wait = untilMillis(run.dueMs, ms);
            at = now + (wait <= 0 ? 0 : (static_cast<uint32_t>(wait) + 999) / 1000);
            count = run.remaining;
        }
        if (!best.time || at < best.time) best = {at, task.key, count, task.gap};
    }
    return best;
}
