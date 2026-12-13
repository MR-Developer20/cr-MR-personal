#pragma once

#include <cstddef>
#include <cstdint>

namespace inkdeck {

// Countdown timer and stopwatch. Time comes in from the caller (millis()), so
// the logic is testable and never reads a clock itself. Unsigned differences
// keep it correct across the millis() wrap.
class Timer {
 public:
  enum class Mode : uint8_t { Countdown, Stopwatch };
  enum class State : uint8_t { Idle, Running, Paused, Finished };

  static constexpr uint32_t kMinMinutes = 1;
  static constexpr uint32_t kMaxMinutes = 90;

  Mode mode() const { return mode_; }
  State state() const { return state_; }
  uint32_t minutes() const { return minutes_; }

  // Mode and length can change only while idle.
  void toggleMode();
  // One step longer (+1) or shorter (-1): 1-minute steps up to 10, then 5.
  void stepMinutes(int direction);

  // Idle or paused -> running; running -> paused; finished -> idle.
  void startPause(uint32_t nowMs);
  // Back to idle with the full countdown length (or zero on the stopwatch).
  void reset();
  // Call often while running. Returns true once, when a countdown reaches zero.
  bool tick(uint32_t nowMs);

  // Countdown: time left. Stopwatch: time elapsed.
  uint32_t displayMs(uint32_t nowMs) const;

  // "25:00"; from 100 minutes up "1:40" (hours:minutes). Writes at most 8 bytes.
  static void format(uint32_t ms, bool roundUp, char* out, size_t outLen);
  void format(uint32_t nowMs, char* out, size_t outLen) const;

 private:
  uint32_t elapsedMs(uint32_t nowMs) const;

  Mode mode_ = Mode::Countdown;
  State state_ = State::Idle;
  uint32_t minutes_ = 25;
  uint32_t startedMs_ = 0;  // millis() when the current run started
  uint32_t bankedMs_ = 0;   // time run before the last pause
};

}  // namespace inkdeck
